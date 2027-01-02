/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeInfrared final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowKeys = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowBits = 2;
  static constexpr uint32_t kRowPulses = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassKey = 0;
  static constexpr uint32_t kClassRepeat = 1;
  static constexpr uint32_t kClassNec = 2;
  static constexpr uint32_t kClassSamsung = 3;
  static constexpr uint32_t kClassRc5 = 4;
  static constexpr uint32_t kClassRc6 = 5;
  static constexpr uint32_t kClassSirc = 6;
  static constexpr uint32_t kClassAddress = 7;
  static constexpr uint32_t kClassLongAddress = 8;
  static constexpr uint32_t kClassCommand = 9;
  static constexpr uint32_t kClassInvertedCommand = 10;
  static constexpr uint32_t kClassExtension = 11;
  static constexpr uint32_t kClassToggle = 12;
  static constexpr uint32_t kClassMode = 13;
  static constexpr uint32_t kClassBit = 14;
  static constexpr uint32_t kClassMark = 15;
  static constexpr uint32_t kClassSpace = 16;
  static constexpr uint32_t kClassInvertedByteWrong = 17;
  static constexpr uint32_t kClassIncompleteFrame = 18;
  static constexpr uint32_t kClassTooManyBits = 19;
  static constexpr uint32_t kClassWrongPulse = 20;
  static constexpr uint32_t kClassUnknownPulse = 21;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
