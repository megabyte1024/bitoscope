/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeOneWire final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBytes = 0;
  static constexpr uint32_t kRowRom = 1;
  static constexpr uint32_t kRowBus = 2;
  static constexpr uint32_t kRowErrors = 3;
  static constexpr uint32_t kRowBits = 4;

  static constexpr uint32_t kClassByte = 0;
  static constexpr uint32_t kClassReset = 1;
  static constexpr uint32_t kClassPresence = 2;
  static constexpr uint32_t kClassNoPresence = 3;
  static constexpr uint32_t kClassReadRom = 4;
  static constexpr uint32_t kClassMatchRom = 5;
  static constexpr uint32_t kClassSkipRom = 6;
  static constexpr uint32_t kClassSearchRom = 7;
  static constexpr uint32_t kClassAlarmSearch = 8;
  static constexpr uint32_t kClassResume = 9;
  static constexpr uint32_t kClassOverdriveSkip = 10;
  static constexpr uint32_t kClassOverdriveMatch = 11;
  static constexpr uint32_t kClassUnknownCommand = 12;
  static constexpr uint32_t kClassRomCode = 13;
  static constexpr uint32_t kClassNoAnswer = 14;
  static constexpr uint32_t kClassWrongCrc = 15;
  static constexpr uint32_t kClassIncompleteByte = 16;
  static constexpr uint32_t kClassIncompleteRomCode = 17;
  static constexpr uint32_t kClassWrongLowTime = 18;
  static constexpr uint32_t kClassRateTooLow = 19;
  static constexpr uint32_t kClassBit = 20;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
