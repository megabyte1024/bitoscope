/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeSdBus final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kDataLines = 4;

  static constexpr uint32_t kRowFields = 0;
  static constexpr uint32_t kRowCommands = 1;
  static constexpr uint32_t kRowResponses = 2;
  static constexpr uint32_t kRowData = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassCommand = 0;
  static constexpr uint32_t kClassIndex = 1;
  static constexpr uint32_t kClassArgument = 2;
  static constexpr uint32_t kClassContent = 3;
  static constexpr uint32_t kClassRegisterContent = 4;
  static constexpr uint32_t kClassCrc7 = 5;
  static constexpr uint32_t kClassBlock = 6;
  static constexpr uint32_t kClassCrcStatus = 7;
  static constexpr uint32_t kClassNegativeCrcStatus = 8;
  static constexpr uint32_t kClassWrongCrcStatus = 9;
  static constexpr uint32_t kClassNoCrcStatus = 10;
  static constexpr uint32_t kClassWrongCrc16 = 11;
  static constexpr uint32_t kClassWrongEndBit = kClassWrongCrc16 + kDataLines;
  static constexpr uint32_t kClassWrongCrc7 = kClassWrongCrc16 + kDataLines + 1;
  static constexpr uint32_t kClassBlockCut = kClassWrongCrc16 + kDataLines + 2;
  static constexpr uint32_t kClassNoResponse = kClassWrongCrc16 + kDataLines + 3;
  static constexpr uint32_t kClassResponse = 32;
  static constexpr uint32_t kClassNamedCommand = 64;
  static constexpr uint32_t kClassNamedApplicationCommand = 128;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
