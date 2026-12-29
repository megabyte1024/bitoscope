/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "facet_client.h"
#include "ipc_messages.h"
#include "property_editor_model.h"

namespace bitoscope::gui_properties {

struct OutputLeftUnknown {
  uint32_t output = 0;
  std::string reason;
  bool operator==(const OutputLeftUnknown&) const = default;
};

struct GeneratorSwitchOff {
  std::string facet;
  uint32_t outputs = 0;
  std::vector<OutputLeftUnknown> leftUnknown;
  std::string unreadable;
  bool allOff() const { return leftUnknown.empty() && unreadable.empty(); }
  bool operator==(const GeneratorSwitchOff&) const = default;
};

struct StopOutputs {
  struct Changed {
    PropertyValue before;
    PropertyValue after;
  };
  uint64_t panel = 0;
  std::string what;
  std::vector<GeneratorSwitchOff> generators;
  std::vector<std::string> unknown;
  std::vector<Changed> changed;
  std::vector<PropertyValue> then;
  bool allOff() const;
};

StopOutputs everyOutputOf(const ipc::DeviceInfo& device);
void stopOutputsLeftUnknown(StopOutputs& stops, host::FacetTransport& transport, std::string_view driverDeviceId);
std::string refusalText(const StopOutputs& answer);
void takeAnswer(const StopOutputs& answer, FacetPropertiesModel& model, GeneratorSwitchOff& shown);
void takeAnswer(const StopOutputs& answer, DevicePropertiesModel& model, std::vector<GeneratorSwitchOff>& shown);

std::expected<StopOutputs, std::string> switchOutputOff(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                        std::string_view propertyId, bool capturing);
std::expected<StopOutputs, std::string> resetOutput(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                    std::string_view propertyId, bool capturing);
std::expected<StopOutputs, std::string> resetGenerator(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                       bool capturing);

}
