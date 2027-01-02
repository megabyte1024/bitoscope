/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"
#include "jtag_shifts.h"

namespace bitoscope::decoders_lowlevel {

class NativeJtag final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kMaxNumberBits = kShiftNumberBits;
  static constexpr uint32_t kPieceBits = kShiftPieceBits;

  static constexpr uint32_t kRowState = 0;
  static constexpr uint32_t kRowTdi = 1;
  static constexpr uint32_t kRowTdo = 2;
  static constexpr uint32_t kRowTdiHex = 3;
  static constexpr uint32_t kRowTdoHex = 4;
  static constexpr uint32_t kRowTdiBits = 5;
  static constexpr uint32_t kRowTdoBits = 6;
  static constexpr uint32_t kRowTrst = 7;
  static constexpr uint32_t kRowSrst = 8;
  static constexpr uint32_t kRowErrors = 9;

  static constexpr uint32_t kClassFirstState = 0;
  static constexpr uint32_t kClassInstruction = kClassFirstState + kTapStates;
  static constexpr uint32_t kClassData = kClassInstruction + 1;
  static constexpr uint32_t kClassInstructionHex = kClassInstruction + 2;
  static constexpr uint32_t kClassDataHex = kClassInstruction + 3;
  static constexpr uint32_t kClassIncompleteShift = kClassInstruction + 4;
  static constexpr uint32_t kClassResetActive = kClassInstruction + 5;
  static constexpr uint32_t kClassBit = kClassInstruction + 6;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
