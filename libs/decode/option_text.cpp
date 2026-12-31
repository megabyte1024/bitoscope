/*
 * SPDX-License-Identifier: MIT
 */

#include "option_text.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <vector>

#include "decoder.h"
#include "numbers_as_text.h"
#include "typed_numbers.h"

namespace bitoscope::decode {

namespace {

bool allDigits(std::string_view s) {
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::expected<int64_t, std::string> integerIn(const OptionSpec& spec, const std::string& text) {
  const auto number = typed_text::readWholeNumber(text, std::format("option '{}'", spec.name));
  if (!number && text.contains(',')) return std::unexpected(number.error());
  const auto magnitude = number ? number->magnitude : std::nullopt;
  const uint64_t most = uint64_t{std::numeric_limits<int64_t>::max()} + (number && number->negative ? 1 : 0);
  const bool spaced = std::ranges::any_of(text, [](unsigned char c) { return std::isspace(c) != 0; });
  if (!magnitude || *magnitude > most || spaced) {
    return std::unexpected(std::format("option '{}' needs whole number, got '{}'", spec.name, text));
  }
  return static_cast<int64_t>(number->negative ? 0 - *magnitude : *magnitude);
}

std::vector<std::string> typedValues(const std::vector<AllowedValue>& allowed) {
  std::vector<std::string> values;
  for (const AllowedValue& one : allowed) values.push_back(one.value);
  return values;
}

std::string listed(const std::vector<std::string>& values) {
  std::string list;
  for (const std::string& value : values) list += std::format("{}{}", list.empty() ? "" : ", ", value);
  return list;
}

}

std::string canonicalOptionText(std::string_view text) {
  const std::size_t dot = text.find('.');
  if (dot == std::string_view::npos || dot == 0) return std::string(text);
  const std::string_view whole = text.substr(0, dot);
  std::string_view fraction = text.substr(dot + 1);
  if (!allDigits(whole) || !allDigits(fraction)) return std::string(text);
  while (!fraction.empty() && fraction.back() == '0') fraction.remove_suffix(1);
  return fraction.empty() ? std::string(whole) : std::format("{}.{}", whole, fraction);
}

std::expected<std::string, std::string> acceptedOptionText(const OptionSpec& spec, const std::string& text) {
  std::optional<int64_t> number;
  if (spec.type == OptionType::Integer) {
    const auto read = integerIn(spec, text);
    if (!read) return std::unexpected(read.error());
    number = *read;
  }
  const std::string canonical = number ? std::to_string(*number) : canonicalOptionText(text);
  const auto offered = [&](const std::vector<std::string>& values) -> std::optional<std::string> {
    for (const std::string& spelling : {text, canonical}) {
      if (std::ranges::find(values, spelling) != values.end()) return spelling;
    }
    return std::nullopt;
  };
  const std::vector<std::string> allowed_values = typedValues(spec.allowed_values);
  if (offered(spec.unsupported_values)) {
    return std::unexpected(std::format("option '{}': '{}' is not supported yet, allowed: {}", spec.name, text,
                                       listed(allowed_values)));
  }
  const auto allowed = offered(allowed_values);
  if (!allowed_values.empty() && !allowed) {
    return std::unexpected(
        std::format("option '{}' cannot be '{}', allowed: {}", spec.name, text, listed(allowed_values)));
  }
  if (number && ((spec.min && *number < *spec.min) || (spec.max && *number > *spec.max))) {
    const auto limit = [](const std::optional<int64_t>& value) {
      return value ? display_text::withThousandsSigned(*value) : std::string("any");
    };
    return std::unexpected(std::format("option '{}' cannot be {}, allowed: {} to {}", spec.name,
                                       display_text::withThousandsSigned(*number), limit(spec.min), limit(spec.max)));
  }
  if (allowed) return *allowed;
  return number ? canonical : text;
}

}
