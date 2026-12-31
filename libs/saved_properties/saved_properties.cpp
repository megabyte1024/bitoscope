/*
 * SPDX-License-Identifier: MIT
 */

#include "saved_properties.h"

#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "device_properties.h"
#include "ipc_la_acquisition.h"
#include "property_text.h"

namespace bitoscope::saved_properties {

namespace props = ipc::props;

namespace {

std::optional<capture::SavedPropertyValue> exactValue(const props::Property& property,
                                                     const props::PropertyValue& value) {
  return std::visit(
      [&](const auto& spec) -> std::optional<capture::SavedPropertyValue> {
        using T = std::decay_t<decltype(spec)>;
        if constexpr (std::is_same_v<T, props::IntegerSpec>) {
          const auto* v = std::get_if<int64_t>(&value.value);
          if (v == nullptr) return std::nullopt;
          return capture::SavedIntegerValue{*v, 0, std::string(device_properties::unitSymbol(property.unit))};
        } else if constexpr (std::is_same_v<T, props::DecimalSpec>) {
          const auto* v = std::get_if<int64_t>(&value.value);
          if (v == nullptr) return std::nullopt;
          return capture::SavedIntegerValue{*v, spec.digits, std::string(device_properties::unitSymbol(property.unit))};
        } else if constexpr (std::is_same_v<T, props::BooleanSpec>) {
          const auto* v = std::get_if<bool>(&value.value);
          if (v == nullptr) return std::nullopt;
          return capture::SavedPropertyValue{*v};
        } else if constexpr (std::is_same_v<T, props::EnumerationSpec>) {
          const auto* idx = std::get_if<props::EnumIndex>(&value.value);
          if (idx == nullptr || idx->index >= spec.items.size()) return std::nullopt;
          const auto& item = spec.items[idx->index];
          capture::SavedEnumValue out;
          if (const auto* s = std::get_if<std::string>(&item)) {
            out.name = *s;
          } else if (const auto* n = std::get_if<int64_t>(&item)) {
            out.number = *n;
            out.digits = spec.digits;
            out.unit = std::string(device_properties::unitSymbol(property.unit));
          } else {
            return std::nullopt;
          }
          return capture::SavedPropertyValue{std::move(out)};
        } else {
          return std::nullopt;
        }
      },
      property.type);
}

}

std::vector<capture::SavedProperty> savedDeviceProperties(std::span<const props::PropertyValue> sent,
                                                          const ipc::DeviceInfo& device) {
  std::map<std::string, props::PropertyValue> analyzerSet;
  for (const props::PropertyValue& v : sent) analyzerSet.emplace(v.id, v);

  std::vector<capture::SavedProperty> out;
  for (const ipc::FacetInfo& facet : device.facets) {
    const bool its_defaults_are_in_use = facet.name == ipc::la::kFacetName;
    if (!its_defaults_are_in_use) continue;
    for (const auto& listing : device_properties::listProperties(facet.properties)) {
      const props::Property& property = *listing.property;
      if (property.changeableDuringCapture) continue;
      props::PropertyValue value;
      if (const auto it = analyzerSet.find(property.id); it != analyzerSet.end()) {
        value = it->second;
      } else {
        auto def = device_properties::effectiveDefault(property);
        if (!def.has_value()) continue;
        value = std::move(*def);
      }
      auto formatted = property_text::formatValue(property, value);
      if (!formatted.has_value()) continue;
      auto exact = exactValue(property, value);
      if (!exact.has_value()) continue;
      capture::SavedProperty saved;
      saved.facet = facet.name;
      saved.id = property.id;
      saved.name = property.name;
      saved.formatted = std::move(*formatted);
      saved.value = std::move(*exact);
      out.push_back(std::move(saved));
    }
  }
  return out;
}

}
