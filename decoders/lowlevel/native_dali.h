/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeDali final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint64_t kLowestRateMilliHz = 20'000'000;

  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowCommands = 2;
  static constexpr uint32_t kRowAnswers = 3;
  static constexpr uint32_t kRowErrors = 4;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
