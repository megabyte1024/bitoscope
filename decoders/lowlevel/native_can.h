/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeCan final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowFields = 0;
  static constexpr uint32_t kRowErrors = 1;
  static constexpr uint32_t kRowBits = 2;

  static constexpr uint32_t kClassStart = 0;
  static constexpr uint32_t kClassId = 1;
  static constexpr uint32_t kClassExtendedId = 2;
  static constexpr uint32_t kClassRemote = 3;
  static constexpr uint32_t kClassFd = 4;
  static constexpr uint32_t kClassRateSwitch = 5;
  static constexpr uint32_t kClassErrorPassive = 6;
  static constexpr uint32_t kClassLength = 7;
  static constexpr uint32_t kClassData = 8;
  static constexpr uint32_t kClassStuffCount = 9;
  static constexpr uint32_t kClassCrc = 10;
  static constexpr uint32_t kClassAck = 11;
  static constexpr uint32_t kClassNoAck = 12;
  static constexpr uint32_t kClassEnd = 13;
  static constexpr uint32_t kClassFalseStart = 14;
  static constexpr uint32_t kClassStuffError = 15;
  static constexpr uint32_t kClassFormError = 16;
  static constexpr uint32_t kClassCrcError = 17;
  static constexpr uint32_t kClassStuffCountError = 18;
  static constexpr uint32_t kClassErrorFrame = 19;
  static constexpr uint32_t kClassOverloadFrame = 20;
  static constexpr uint32_t kClassFrameCutOff = 21;
  static constexpr uint32_t kClassRateTooLow = 22;
  static constexpr uint32_t kClassXl = 23;
  static constexpr uint32_t kClassNotDecoded = 24;
  static constexpr uint32_t kClassBit = 25;
  static constexpr uint32_t kClassStuffBit = 26;

  static constexpr uint64_t kSamplesPerBit = 3;

  static constexpr uint64_t kHeaderRemote = uint64_t{1} << 30;
  static constexpr uint64_t kHeaderExtended = uint64_t{1} << 31;
  static constexpr uint64_t kHeaderFd = uint64_t{1} << 32;
  static constexpr uint64_t kHeaderRateSwitch = uint64_t{1} << 33;
  static constexpr uint64_t kHeaderErrorPassive = uint64_t{1} << 34;
  static constexpr uint32_t kHeaderLengthShift = 40;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
