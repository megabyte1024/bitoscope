/*
 * SPDX-License-Identifier: MIT
 */

#include "spec_display.h"

#include "decoder_registry.h"

namespace bitoscope::decode {

std::string shownName(const std::string& typed, const std::string& stated) { return stated.empty() ? typed : stated; }

std::string displayOf(const Decoder& decoder) { return shownName(decoder.name(), decoder.display()); }
std::string displayOf(const ChannelSpec& channel) { return shownName(channel.name, channel.display); }
std::string displayOf(const OptionSpec& option) { return shownName(option.name, option.display); }
std::string displayOf(const AllowedValue& allowed) { return shownName(allowed.value, allowed.display); }
std::string displayOf(const InputSpec& input) { return shownName(input.name, input.display); }
std::string displayOf(const OutputSpec& output) { return shownName(output.name, output.display); }

std::string displayOf(const DecoderRegistry& decoders, std::string_view id) {
  const auto decoder = decoders.create(id);
  return decoder ? displayOf(**decoder) : std::string(id);
}

}
