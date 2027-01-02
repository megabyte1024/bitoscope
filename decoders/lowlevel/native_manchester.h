/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeManchester final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowWords = 1;
  static constexpr uint32_t kRowBursts = 2;
  static constexpr uint32_t kRowErrors = 3;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassWord = 1;
  static constexpr uint32_t kClassBurst = 2;
  static constexpr uint32_t kClassEdgeMissing = 3;
  static constexpr uint32_t kClassEdgeAtWrongPlace = 4;
  static constexpr uint32_t kClassPhaseNotKnown = 5;
  static constexpr uint32_t kClassIncompleteWord = 6;
  static constexpr uint32_t kClassBeganBefore = 7;

  static constexpr uint32_t kMostSyncBits = 64;
  static constexpr uint32_t kMostBitRate = 250'000'000;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
