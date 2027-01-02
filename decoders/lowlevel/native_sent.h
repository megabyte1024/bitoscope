/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeSent final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowPulses = 0;
  static constexpr uint32_t kRowMessages = 1;
  static constexpr uint32_t kRowSerial = 2;
  static constexpr uint32_t kRowSerialId = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassCalibration = 0;
  static constexpr uint32_t kClassStatus = 1;
  static constexpr uint32_t kClassData = 2;
  static constexpr uint32_t kClassCrc = 3;
  static constexpr uint32_t kClassPause = 4;
  static constexpr uint32_t kClassMessage = 5;
  static constexpr uint32_t kClassChannels = 6;
  static constexpr uint32_t kClassSerialMessage = 7;
  static constexpr uint32_t kClassSerialId = 8;
  static constexpr uint32_t kClassWrongCrc = 9;
  static constexpr uint32_t kClassWrongSerialCrc = 10;
  static constexpr uint32_t kClassNibbleOutOfRange = 11;
  static constexpr uint32_t kClassMessageCut = 12;
  static constexpr uint32_t kClassCalibrationChanged = 13;
  static constexpr uint32_t kClassNoCalibration = 14;
  static constexpr uint32_t kClassWrongInvertedNibble = 15;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
