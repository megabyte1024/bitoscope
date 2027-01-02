/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativePsi5 final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowFrames = 2;
  static constexpr uint32_t kRowSlots = 3;
  static constexpr uint32_t kRowSerialId = 4;
  static constexpr uint32_t kRowSerial = 5;
  static constexpr uint32_t kRowErrors = 6;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassStart = 1;
  static constexpr uint32_t kClassMessaging = 2;
  static constexpr uint32_t kClassFrameControl = 3;
  static constexpr uint32_t kClassStatus = 4;
  static constexpr uint32_t kClassDataB = 5;
  static constexpr uint32_t kClassDataA = 6;
  static constexpr uint32_t kClassParity = 7;
  static constexpr uint32_t kClassCrc = 8;
  static constexpr uint32_t kClassData = 9;
  static constexpr uint32_t kClassSensorReady = 10;
  static constexpr uint32_t kClassSensorReadyUnlocked = 11;
  static constexpr uint32_t kClassSensorBusy = 12;
  static constexpr uint32_t kClassServiceMode = 13;
  static constexpr uint32_t kClassSensorDefect = 14;
  static constexpr uint32_t kClassResponseOk = 15;
  static constexpr uint32_t kClassResponseError = 16;
  static constexpr uint32_t kClassReservedCode = 17;
  static constexpr uint32_t kClassBlockId = 18;
  static constexpr uint32_t kClassDataNibble = 19;
  static constexpr uint32_t kClassSlotDelay = 20;
  static constexpr uint32_t kClassSerialId = 21;
  static constexpr uint32_t kClassSerialMessage = 22;
  static constexpr uint32_t kClassWrongStartBits = 23;
  static constexpr uint32_t kClassWrongManchester = 24;
  static constexpr uint32_t kClassFrameTooShort = 25;
  static constexpr uint32_t kClassFrameTooLong = 26;
  static constexpr uint32_t kClassGapTooShort = 27;
  static constexpr uint32_t kClassWrongParity = 28;
  static constexpr uint32_t kClassWrongCrc = 29;
  static constexpr uint32_t kClassWrongSerialCrc = 30;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
