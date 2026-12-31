/*
 * SPDX-License-Identifier: MIT
 */

#include "setting_names.h"

#include "decoder.h"
#include "spec_display.h"

namespace bitoscope::decode {

SettingNames::SettingNames(const Decoder& decoder) {
  for (const ChannelSpec& channel : decoder.channels()) names_[channel.name] = displayOf(channel);
  for (const InputSpec& input : decoder.inputs()) names_[input.name] = displayOf(input);
  for (const OptionSpec& option : decoder.options()) {
    names_[option.name] = displayOf(option);
    for (const AllowedValue& allowed : option.allowed_values) values_[option.name][allowed.value] = displayOf(allowed);
  }
}

std::string SettingNames::name(std::string_view setting) const {
  const auto stated = names_.find(std::string(setting));
  return stated == names_.end() ? std::string(setting) : stated->second;
}

std::string SettingNames::value(std::string_view option, std::string_view value) const {
  const auto stated = values_.find(std::string(option));
  if (stated == values_.end()) return std::string(value);
  const auto shown = stated->second.find(std::string(value));
  return shown == stated->second.end() ? std::string(value) : shown->second;
}

}
