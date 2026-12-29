/*
 * SPDX-License-Identifier: MIT
 */

#include "generator_switch_off.h"

#include <algorithm>
#include <format>
#include <utility>

#include "generator_facet.h"
#include "siggen_pipe_client.h"

namespace bitoscope::gui_properties {

namespace {

constexpr uint32_t kMostOutputs = 32;

std::unexpected<std::string> lockedWhileCapturing() {
  return std::unexpected(std::string("signal generator locked while device captures; nothing changed"));
}

GeneratorSwitchOff everyOutputOf(const ipc::FacetInfo& facet) {
  GeneratorSwitchOff generator;
  generator.facet = facet.name;
  const auto capabilities = host::pipe::SiggenClient::parseCapabilities(facet.info);
  if (!capabilities) {
    generator.unreadable = capabilities.error();
    return generator;
  }
  generator.outputs = capabilities->num_ports;
  if (generator.outputs > kMostOutputs) {
    generator.unreadable =
        std::format("generator lists {} outputs, at most {} are possible", generator.outputs, kMostOutputs);
    return generator;
  }
  for (uint32_t output = 0; output < generator.outputs; ++output) generator.leftUnknown.push_back({output, {}});
  return generator;
}

template <typename Change>
std::expected<StopOutputs, std::string> changeAndStop(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                      bool stateUnknown, Change change) {
  if (stateUnknown && !generator.unreadable.empty()) return std::unexpected(generator.unreadable);
  const std::vector<PropertyValue> before = model.valuesToSend();
  StopOutputs stops;
  if (stateUnknown) {
    stops.unknown = model.takeUnknownState();
    stops.generators.push_back(generator);
    generator.leftUnknown.clear();
  }
  if (auto changed = change(); !changed) {
    model.markUnknown(stops.unknown);
    if (stateUnknown) generator = std::move(stops.generators.front());
    return std::unexpected(std::move(changed.error()));
  }
  for (const PropertyValue& value : before) {
    if (const PropertyValue* now = model.valueOf(value.id); now != nullptr && *now != value) {
      stops.changed.push_back({value, *now});
    }
  }
  return stops;
}

}

bool StopOutputs::allOff() const {
  return std::ranges::all_of(generators, [](const GeneratorSwitchOff& generator) { return generator.allOff(); });
}

StopOutputs everyOutputOf(const ipc::DeviceInfo& device) {
  StopOutputs stops;
  for (const ipc::FacetInfo& facet : device.facets) {
    if (isGeneratorFacet(facet.name)) stops.generators.push_back(everyOutputOf(facet));
  }
  return stops;
}

void stopOutputsLeftUnknown(StopOutputs& stops, host::FacetTransport& transport, std::string_view driverDeviceId) {
  for (GeneratorSwitchOff& generator : stops.generators) {
    if (!generator.unreadable.empty()) continue;
    host::pipe::SiggenCapabilities capabilities;
    capabilities.num_ports = generator.outputs;
    host::pipe::SiggenClient client(host::FacetClient(transport, std::string(driverDeviceId), generator.facet),
                                    std::move(capabilities));
    std::vector<OutputLeftUnknown> refused;
    for (const OutputLeftUnknown& output : generator.leftUnknown) {
      if (auto stopped = client.stop(uint32_t{1} << output.output); !stopped) {
        refused.push_back(OutputLeftUnknown{output.output, std::move(stopped.error())});
      }
    }
    generator.leftUnknown = std::move(refused);
  }
}

std::string refusalText(const StopOutputs& answer) {
  std::string text;
  const auto add = [&text](const std::string& part) { text += std::format("{}{}", text.empty() ? "" : "; ", part); };
  for (const GeneratorSwitchOff& generator : answer.generators) {
    if (!generator.unreadable.empty()) add(generator.unreadable);
    for (const OutputLeftUnknown& output : generator.leftUnknown) {
      add(std::format("output {}: {}", output.output, output.reason));
    }
  }
  return text;
}

void takeAnswer(const StopOutputs& answer, FacetPropertiesModel& model, GeneratorSwitchOff& shown) {
  for (const GeneratorSwitchOff& generator : answer.generators) {
    if (generator.facet == shown.facet) shown = generator;
  }
  if (shown.allOff()) return;
  if (answer.unknown.empty()) {
    model.markBooleansUnknown();
  } else {
    model.markUnknown(answer.unknown);
  }
  for (const StopOutputs::Changed& changed : answer.changed) {
    const PropertyValue* now = model.valueOf(changed.after.id);
    if (now != nullptr && *now == changed.after) model.putBack(changed.before);
  }
}

void takeAnswer(const StopOutputs& answer, DevicePropertiesModel& model, std::vector<GeneratorSwitchOff>& shown) {
  for (const GeneratorSwitchOff& generator : answer.generators) {
    auto known = std::ranges::find(shown, generator.facet, &GeneratorSwitchOff::facet);
    if (known == shown.end()) known = shown.insert(shown.end(), generator);
    if (FacetPropertiesModel* facet = model.facet(generator.facet); facet != nullptr) {
      takeAnswer(answer, *facet, *known);
    } else {
      *known = generator;
    }
  }
}

std::expected<StopOutputs, std::string> switchOutputOff(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                        std::string_view propertyId, bool capturing) {
  if (capturing) return lockedWhileCapturing();
  return changeAndStop(generator, model, model.isStateUnknown(propertyId),
                       [&] { return model.setBoolean(propertyId, false, capturing); });
}

std::expected<StopOutputs, std::string> resetOutput(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                    std::string_view propertyId, bool capturing) {
  if (capturing) return lockedWhileCapturing();
  return changeAndStop(generator, model, model.isStateUnknown(propertyId),
                       [&]() -> std::expected<void, std::string> {
                         model.resetToDefault(propertyId);
                         return {};
                       });
}

std::expected<StopOutputs, std::string> resetGenerator(GeneratorSwitchOff& generator, FacetPropertiesModel& model,
                                                       bool capturing) {
  if (capturing) return lockedWhileCapturing();
  return changeAndStop(generator, model, model.anyStateUnknown(), [&]() -> std::expected<void, std::string> {
    model.resetAllToDefault();
    return {};
  });
}

}
