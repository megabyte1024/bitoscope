/*
 * SPDX-License-Identifier: MIT
 */

#include "lane_decoding.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

#include "derivation_context.h"

namespace bitoscope::gui_decode {

namespace {

decode::OptionMap optionsThatChangeWords(const decode::Decoder& decoder) {
  decode::OptionMap options = decoder.resolvedOptions();
  for (const std::string& name : derivedRowEnableOptions(decoder)) options.erase(name);
  return options;
}

class SameDecoding {
 public:
  SameDecoding(std::span<const DecoderConfig> lanes, std::span<const decode::ChainInstance> wanted,
               const decode::DecoderRegistry& registry, std::span<const CapturedChannel> captured)
      : lanes_(lanes), wanted_(wanted), registry_(registry), captured_(captured) {}

  bool holds(std::size_t lane, std::size_t instance) const {
    const decode::Decoder& wanted = *wanted_[instance].decoder;
    return lanes_[lane].decoderName() == wanted.name() && sameSettings(lanes_[lane], wanted) &&
           sameInputs(lane, wanted_[instance].inputs);
  }

 private:
  std::optional<std::uint32_t> placeOf(std::uint32_t deviceChannel) const {
    const auto found = std::ranges::find(captured_, deviceChannel, &CapturedChannel::deviceChannel);
    if (found == captured_.end()) return std::nullopt;
    return static_cast<std::uint32_t>(found - captured_.begin());
  }

  bool sameSettings(const DecoderConfig& lane, const decode::Decoder& wanted) const {
    const auto made = registry_.create(lane.decoderName());
    if (!made) return false;
    decode::Decoder& decoder = **made;
    decode::ChannelMap channels;
    for (const decode::ChannelSpec& spec : decoder.channels()) {
      const auto bound = lane.channelBinding(spec.name);
      if (!bound) continue;
      const auto place = placeOf(*bound);
      if (!place) return false;
      channels[spec.name] = *place;
    }
    decode::OptionMap options;
    for (const decode::OptionSpec& spec : decoder.options()) options[spec.name] = lane.optionValue(spec.name, spec);
    return channels == wanted.boundChannels() && decoder.configure(channels, options, wanted.boundInputs()) &&
           optionsThatChangeWords(decoder) == optionsThatChangeWords(wanted);
  }

  bool sameInputs(std::size_t lane, const std::vector<decode::ChainBinding>& wanted) const {
    return lanes_[lane].inputBindings().size() == wanted.size() &&
           std::ranges::all_of(wanted, [&](const decode::ChainBinding& input) { return reads(lane, input); });
  }

  bool reads(std::size_t lane, const decode::ChainBinding& wanted) const {
    const std::optional<std::string> binding = lanes_[lane].inputBinding(wanted.input);
    for (std::size_t lower = 0; binding && lower < lane; ++lower) {
      if (*binding == std::format("{}.{}", lanes_[lower].id(), wanted.output) && holds(lower, wanted.from)) return true;
    }
    return false;
  }

  std::span<const DecoderConfig> lanes_;
  std::span<const decode::ChainInstance> wanted_;
  const decode::DecoderRegistry& registry_;
  std::span<const CapturedChannel> captured_;
};

}

std::optional<std::size_t> laneDecodingAs(std::span<const DecoderConfig> lanes,
                                          std::span<const decode::ChainInstance> wanted,
                                          const decode::DecoderRegistry& registry,
                                          std::span<const CapturedChannel> captured) {
  if (wanted.empty()) return std::nullopt;
  const SameDecoding same(lanes, wanted, registry, captured);
  for (std::size_t lane = 0; lane < lanes.size(); ++lane) {
    if (same.holds(lane, wanted.size() - 1)) return lane;
  }
  return std::nullopt;
}

}
