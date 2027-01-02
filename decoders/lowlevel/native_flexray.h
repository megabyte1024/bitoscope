/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeFlexray final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowFrames = 2;
  static constexpr uint32_t kRowSymbols = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassTss = 1;
  static constexpr uint32_t kClassFrameStart = 2;
  static constexpr uint32_t kClassReservedBit = 3;
  static constexpr uint32_t kClassPreamble = 4;
  static constexpr uint32_t kClassNmVectorPresent = 5;
  static constexpr uint32_t kClassMessageIdPresent = 6;
  static constexpr uint32_t kClassNullIndicator = 7;
  static constexpr uint32_t kClassSyncIndicator = 8;
  static constexpr uint32_t kClassStartupIndicator = 9;
  static constexpr uint32_t kClassFrameId = 10;
  static constexpr uint32_t kClassPayloadLength = 11;
  static constexpr uint32_t kClassHeaderCrc = 12;
  static constexpr uint32_t kClassCycle = 13;
  static constexpr uint32_t kClassMessageId = 14;
  static constexpr uint32_t kClassData = 15;
  static constexpr uint32_t kClassFrameCrcA = 16;
  static constexpr uint32_t kClassFrameCrcB = 17;
  static constexpr uint32_t kClassFrameCrc = 18;
  static constexpr uint32_t kClassFrameEnd = 19;
  static constexpr uint32_t kClassDts = 20;
  static constexpr uint32_t kClassFrame = 21;
  static constexpr uint32_t kClassNullFrame = 22;
  static constexpr uint32_t kClassSyncFrame = 23;
  static constexpr uint32_t kClassStartupFrame = 24;
  static constexpr uint32_t kClassCasOrMts = 25;
  static constexpr uint32_t kClassWakeupSymbol = 26;
  static constexpr uint32_t kClassWrongFrameStart = 27;
  static constexpr uint32_t kClassWrongByteStart = 28;
  static constexpr uint32_t kClassWrongHeaderCrc = 29;
  static constexpr uint32_t kClassWrongFrameCrc = 30;
  static constexpr uint32_t kClassWrongFrameEnd = 31;
  static constexpr uint32_t kClassFrameCut = 32;
  static constexpr uint32_t kClassLineLow = 33;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
