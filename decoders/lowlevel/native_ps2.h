/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativePs2 final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint64_t kLowestRateMilliHz = 200'000'000;

  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowBytes = 1;
  static constexpr uint32_t kRowBus = 2;
  static constexpr uint32_t kRowErrors = 3;

  static constexpr uint32_t kClassFromDevice = 0;
  static constexpr uint32_t kClassToDevice = 1;
  static constexpr uint32_t kClassParity = 2;
  static constexpr uint32_t kClassNoAck = 3;
  static constexpr uint32_t kClassIncomplete = 4;
  static constexpr uint32_t kClassStop = 5;
  static constexpr uint32_t kClassRequest = 6;
  static constexpr uint32_t kClassHeld = 7;
  static constexpr uint32_t kClassBit = 8;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
