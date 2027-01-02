/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeSwim final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint64_t kLowestRateMilliHz = 16'000'000'000;

  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowBytes = 1;
  static constexpr uint32_t kRowFields = 2;
  static constexpr uint32_t kRowOperations = 3;
  static constexpr uint32_t kRowControl = 4;
  static constexpr uint32_t kRowErrors = 5;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassSrst = 1;
  static constexpr uint32_t kClassRotf = 2;
  static constexpr uint32_t kClassWotf = 3;
  static constexpr uint32_t kClassReserved = 4;
  static constexpr uint32_t kClassHostByte = 5;
  static constexpr uint32_t kClassChipByte = 6;
  static constexpr uint32_t kClassCount = 7;
  static constexpr uint32_t kClassAddress = 8;
  static constexpr uint32_t kClassDataRead = 9;
  static constexpr uint32_t kClassDataWritten = 10;
  static constexpr uint32_t kClassSystemReset = 11;
  static constexpr uint32_t kClassRead = 12;
  static constexpr uint32_t kClassWrite = 13;
  static constexpr uint32_t kClassEntry = 14;
  static constexpr uint32_t kClassSync = 15;
  static constexpr uint32_t kClassReset = 16;
  static constexpr uint32_t kClassParity = 17;
  static constexpr uint32_t kClassNack = 18;
  static constexpr uint32_t kClassNoAck = 19;
  static constexpr uint32_t kClassIncomplete = 20;
  static constexpr uint32_t kClassWrongPulse = 21;
  static constexpr uint32_t kClassCut = 22;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
