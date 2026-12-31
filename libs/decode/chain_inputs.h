/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "decoder.h"
#include "decoder_chain.h"
#include "decoder_registry.h"

namespace bitoscope::decode {

std::expected<BoundInput, std::string> readOutput(std::string_view id, const Decoder& lower, std::string_view output);

std::expected<void, SettingRefusal> checkInputsFit(const Decoder& reader, const InputMap& inputs,
                                                   const DecoderRegistry& decoders);

struct ReadFrom {
  std::string input;
  std::string_view id;
  const Decoder* lower = nullptr;
  std::string output;
};

std::expected<void, std::string> configureReading(Decoder& decoder, const ChannelMap& channels,
                                                  const OptionMap& options, std::span<const ReadFrom> reads,
                                                  const DecoderRegistry& decoders);

void setWanted(std::span<ChainInstance> instances);

}
