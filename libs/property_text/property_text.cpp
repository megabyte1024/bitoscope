/*
 * SPDX-License-Identifier: MIT
 */

#include "property_text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

#include "device_properties.h"
#include "typed_numbers.h"

namespace bitoscope::property_text {

namespace props = ipc::props;
using device_properties::checkValue;
using device_properties::findProperty;
using device_properties::formatNumber;
using device_properties::listProperties;
using device_properties::PropertyListing;
using device_properties::unitSymbol;
using props::Property;
using props::PropertyNode;
using props::PropertyValue;

namespace {

constexpr std::array<std::pair<std::string_view, int>, 7> kPrefixLetters = {{
    {"p", -12}, {"n", -9}, {"u", -6}, {"m", -3}, {"k", 3}, {"M", 6}, {"G", 9}}};

std::optional<int> prefixExponent(char c) {
  for (const auto& [letter, exp] : kPrefixLetters) {
    if (letter.front() == c) return exp;
  }
  return std::nullopt;
}

std::expected<int, std::string> parseUnitSuffix(std::string_view rest, props::Unit unit,
                                                std::string_view propertyName) {
  const std::string_view symbol = unitSymbol(unit);
  const auto matches = [&](std::string_view remainder) { return remainder.empty() || remainder == symbol; };
  if (matches(rest)) return 0;
  if (!rest.empty()) {
    if (const auto exp = prefixExponent(rest.front())) {
      if (matches(rest.substr(1))) return *exp;
    }
  }
  if (symbol.empty()) {
    return std::unexpected(std::format("\"{}\": '{}' takes no unit or prefix", propertyName, rest));
  }
  return std::unexpected(
      std::format("\"{}\": '{}' is not recognized prefix or unit (expected {}, "
                  "optionally with p/n/u/m/k/M/G)",
                  propertyName, rest, symbol));
}

std::expected<int64_t, std::string> parseNumericText(std::string_view text, props::Unit unit,
                                                      uint32_t digits, std::string_view propertyName) {
  const auto number = typed_text::readNumber(text, std::format("\"{}\"", propertyName));
  if (!number) return std::unexpected(number.error());
  if (number->digits.empty()) {
    return std::unexpected(std::format("\"{}\": '{}' is not number", propertyName, text));
  }
  const auto prefixExp = parseUnitSuffix(number->unit, unit, propertyName);
  if (!prefixExp) return std::unexpected(prefixExp.error());
  const auto magnitude = typed_text::timesPowerOfTen(*number, *prefixExp + static_cast<int>(digits));
  if (!magnitude && magnitude.error() == typed_text::NotWhole::Finer) {
    return std::unexpected(std::format(
        "\"{}\": '{}' is finer than its {} digit(s); it is never rounded", propertyName, text, digits));
  }
  const uint64_t most = uint64_t{std::numeric_limits<int64_t>::max()} + (number->negative ? 1 : 0);
  if (!magnitude || *magnitude > most) {
    return std::unexpected(std::format("\"{}\": '{}' is too large to represent", propertyName, text));
  }
  return static_cast<int64_t>(number->negative ? 0 - *magnitude : *magnitude);
}

std::optional<bool> parseBoolean(std::string_view text) {
  std::string lower(text);
  std::transform(lower.begin(), lower.end(), lower.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  static constexpr std::array<std::string_view, 5> kTrue = {"on", "true", "1", "enable", "yes"};
  static constexpr std::array<std::string_view, 5> kFalse = {"off", "false", "0", "disable", "no"};
  for (const auto s : kTrue) {
    if (lower == s) return true;
  }
  for (const auto s : kFalse) {
    if (lower == s) return false;
  }
  return std::nullopt;
}

}

std::expected<PropertyValue, std::string> parseValue(const Property& property, std::string_view text) {
  return std::visit(
      [&](const auto& spec) -> std::expected<PropertyValue, std::string> {
        using T = std::decay_t<decltype(spec)>;
        if constexpr (std::is_same_v<T, props::IntegerSpec>) {
          const auto v = parseNumericText(text, property.unit, 0, property.name);
          if (!v.has_value()) return std::unexpected(v.error());
          return PropertyValue{property.id, *v};
        } else if constexpr (std::is_same_v<T, props::DecimalSpec>) {
          const auto v = parseNumericText(text, property.unit, spec.digits, property.name);
          if (!v.has_value()) return std::unexpected(v.error());
          return PropertyValue{property.id, *v};
        } else if constexpr (std::is_same_v<T, props::BooleanSpec>) {
          const auto v = parseBoolean(text);
          if (!v.has_value()) {
            return std::unexpected(std::format(
                "\"{}\": '{}' is not on/off, true/false, 1/0, enable/disable or yes/no", property.name, text));
          }
          return PropertyValue{property.id, *v};
        } else if constexpr (std::is_same_v<T, props::EnumerationSpec>) {
          for (size_t i = 0; i < spec.items.size(); ++i) {
            if (const auto* s = std::get_if<std::string>(&spec.items[i]); s != nullptr && *s == text) {
              return PropertyValue{property.id, props::EnumIndex{static_cast<uint32_t>(i)}};
            }
          }
          const auto number = parseNumericText(text, property.unit, spec.digits, property.name);
          if (number.has_value()) {
            for (size_t i = 0; i < spec.items.size(); ++i) {
              if (const auto* n = std::get_if<int64_t>(&spec.items[i]); n != nullptr && *n == *number) {
                return PropertyValue{property.id, props::EnumIndex{static_cast<uint32_t>(i)}};
              }
            }
            return std::unexpected(
                std::format("\"{}\": '{}' does not match any of its items", property.name, text));
          }
          return std::unexpected(
              std::format("\"{}\": '{}' is not one of its items by name or by number", property.name, text));
        } else {
          return std::unexpected(
              std::format("\"{}\": has property type this build does not recognize", property.name));
        }
      },
      property.type);
}

std::expected<std::string, std::string> formatValue(const Property& property, const PropertyValue& value) {
  return std::visit(
      [&](const auto& spec) -> std::expected<std::string, std::string> {
        using T = std::decay_t<decltype(spec)>;
        if constexpr (std::is_same_v<T, props::IntegerSpec>) {
          const auto* v = std::get_if<int64_t>(&value.value);
          if (v == nullptr) return std::unexpected(std::format("\"{}\": not integer value", property.name));
          return formatNumber(*v, 0, property.unit);
        } else if constexpr (std::is_same_v<T, props::DecimalSpec>) {
          const auto* v = std::get_if<int64_t>(&value.value);
          if (v == nullptr) return std::unexpected(std::format("\"{}\": not decimal value", property.name));
          return formatNumber(*v, spec.digits, property.unit);
        } else if constexpr (std::is_same_v<T, props::BooleanSpec>) {
          const auto* v = std::get_if<bool>(&value.value);
          if (v == nullptr) return std::unexpected(std::format("\"{}\": not boolean value", property.name));
          if (spec.style == props::BooleanStyle::enableDisable) {
            return std::string(*v ? "enabled" : "disabled");
          }
          return std::string(*v ? "on" : "off");
        } else if constexpr (std::is_same_v<T, props::EnumerationSpec>) {
          const auto* idx = std::get_if<props::EnumIndex>(&value.value);
          if (idx == nullptr || idx->index >= spec.items.size()) {
            return std::unexpected(std::format("\"{}\": not one of its enumeration items", property.name));
          }
          const auto& item = spec.items[idx->index];
          if (const auto* s = std::get_if<std::string>(&item)) return *s;
          if (const auto* n = std::get_if<int64_t>(&item)) return formatNumber(*n, spec.digits, property.unit);
          return std::unexpected(std::format("\"{}\": item {} is kind this build does not recognize",
                                             property.name, idx->index));
        } else {
          return std::unexpected(
              std::format("\"{}\": has property type this build does not recognize", property.name));
        }
      },
      property.type);
}

std::expected<std::vector<PropertyValue>, std::string> readSettings(
    const std::vector<PropertyNode>& nodes, const std::map<std::string, std::string>& settings) {
  std::vector<PropertyValue> values;
  values.reserve(settings.size());
  for (const auto& [id, text] : settings) {
    const std::string typed = std::format("{}={}: ", id, text);
    const Property* property = findProperty(nodes, id);
    if (property == nullptr) {
      std::string ids;
      for (const PropertyListing& listed : listProperties(nodes)) {
        ids += std::format("{}{}", ids.empty() ? "" : ", ", listed.property->id);
      }
      return std::unexpected(std::format(
          "{}no property has id '{}'; {}", typed, id,
          ids.empty() ? std::string("this device lists no properties") : std::format("ids are: {}", ids)));
    }
    auto value = parseValue(*property, text);
    if (!value.has_value()) return std::unexpected(typed + value.error());
    constexpr bool capturing = false;
    if (auto allowed = checkValue(*property, *value, capturing); !allowed.has_value()) {
      return std::unexpected(typed + allowed.error());
    }
    values.push_back(std::move(*value));
  }
  return values;
}

}
