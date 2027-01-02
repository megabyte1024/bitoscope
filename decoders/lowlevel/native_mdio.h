/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeMdio final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kPreambleBits = 32;

  static constexpr uint32_t kRowFrames = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowErrors = 2;
  static constexpr uint32_t kRowBits = 3;

  static constexpr uint32_t kClassFrame = 0;
  static constexpr uint32_t kClassPreamble = 1;
  static constexpr uint32_t kClassStart = 2;
  static constexpr uint32_t kClassRead = 3;
  static constexpr uint32_t kClassWrite = 4;
  static constexpr uint32_t kClassAddress = 5;
  static constexpr uint32_t kClassReadIncrement = 6;
  static constexpr uint32_t kClassPhy = 7;
  static constexpr uint32_t kClassRegister = 8;
  static constexpr uint32_t kClassPort = 9;
  static constexpr uint32_t kClassDevice = 10;
  static constexpr uint32_t kClassTurnaround = 11;
  static constexpr uint32_t kClassData = 12;
  static constexpr uint32_t kClassRegisterAddress = 13;
  static constexpr uint32_t kClassWrongOperation = 14;
  static constexpr uint32_t kClassWrongTurnaround = 15;
  static constexpr uint32_t kClassNoAnswer = 16;
  static constexpr uint32_t kClassIncompleteFrame = 17;
  static constexpr uint32_t kClassBit = 18;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
