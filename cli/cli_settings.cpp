/*
 * SPDX-License-Identifier: MIT
 */

#include "cli_settings.h"

#include <format>
#include <variant>

#include "device_properties.h"
#include "ipc_la_acquisition.h"
#include "numbers_as_text.h"
#include "property_text.h"
#include "rate_ceiling.h"

namespace bitoscope::cli {

namespace {

const std::vector<ipc::props::PropertyNode>& analyzerTree(const host::pipe::DriverDevice& session) {
  static const std::vector<ipc::props::PropertyNode> kNone;
  for (const ipc::FacetInfo& facet : session.device.facets) {
    if (facet.name == ipc::la::kFacetName) return facet.properties;
  }
  return kNone;
}

}

std::expected<std::vector<ipc::props::PropertyValue>, std::string> readAnalyzerSettings(
    const std::map<std::string, std::string>& settings, const host::pipe::DriverDevice& session) {
  auto values = property_text::readSettings(analyzerTree(session), settings);
  if (!values) {
    return std::unexpected(std::format("settings for '{}' were refused - nothing was started: {}",
                                       session.driver_device_id, values.error()));
  }
  return std::move(*values);
}

std::string describeAnalyzerSettings(const std::vector<ipc::props::PropertyValue>& values,
                                     const host::pipe::DriverDevice& session) {
  const auto& tree = analyzerTree(session);
  std::string line;
  for (const ipc::props::PropertyValue& value : values) {
    std::string text = "?";
    if (const auto* property = device_properties::findProperty(tree, value.id)) {
      if (auto formatted = property_text::formatValue(*property, value)) text = std::move(*formatted);
    }
    line += std::format("{}{}={}", line.empty() ? "" : " ", value.id, text);
  }
  return line;
}

std::expected<void, std::string> checkRateCeiling(uint64_t sample_rate_milli_hz, uint32_t channel_mask,
                                                   const host::pipe::LaCapabilities& capabilities) {
  const auto ceiling = capabilities.rateCeiling(channel_mask);
  if (!ceiling || sample_rate_milli_hz <= ceiling->milliHz) return {};
  return std::unexpected(std::format("{}; {} was asked for", ipc::la::ceilingText(*ceiling),
                                     display_text::formatFrequency(sample_rate_milli_hz)));
}

}
