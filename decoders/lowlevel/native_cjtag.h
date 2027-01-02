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

class NativeCjtag final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowEscapes = 1;
  static constexpr uint32_t kRowControl = 2;
  static constexpr uint32_t kRowCommands = 3;
  static constexpr uint32_t kRowState = 4;
  static constexpr uint32_t kRowTdiBits = 5;
  static constexpr uint32_t kRowTdiHex = 6;
  static constexpr uint32_t kRowTdi = 7;
  static constexpr uint32_t kRowTdoBits = 8;
  static constexpr uint32_t kRowTdoHex = 9;
  static constexpr uint32_t kRowTdo = 10;
  static constexpr uint32_t kRowErrors = 11;

  static constexpr uint32_t kClassBitTmsc = 0;
  static constexpr uint32_t kClassBitNtdi = 1;
  static constexpr uint32_t kClassBitTms = 2;
  static constexpr uint32_t kClassBitRdy = 3;
  static constexpr uint32_t kClassBitTdo = 4;
  static constexpr uint32_t kClassBitOac = 5;
  static constexpr uint32_t kClassBitEc = 6;
  static constexpr uint32_t kClassBitRegister = 7;
  static constexpr uint32_t kClassBitCp = 8;

  static constexpr uint32_t kClassCustomEscape = 9;
  static constexpr uint32_t kClassDeselectionEscape = 10;
  static constexpr uint32_t kClassSelectionEscape = 11;
  static constexpr uint32_t kClassResetEscape = 12;

  static constexpr uint32_t kClassActivationCode = 13;
  static constexpr uint32_t kClassExtensionCode = 14;
  static constexpr uint32_t kClassRegisterState = 15;
  static constexpr uint32_t kClassCheckPacket = 16;
  static constexpr uint32_t kClassCheckReset = 17;
  static constexpr uint32_t kClassJscan0 = 18;
  static constexpr uint32_t kClassOscan0 = 22;
  static constexpr uint32_t kClassOscan1 = 23;
  static constexpr uint32_t kClassReservedFormat = 30;

  static constexpr uint32_t kClassZeroBitScan = 31;
  static constexpr uint32_t kClassLevelLocked = 32;
  static constexpr uint32_t kClassStmc = 33;
  static constexpr uint32_t kClassStc1 = 34;
  static constexpr uint32_t kClassStc2 = 35;
  static constexpr uint32_t kClassStfmt = 36;
  static constexpr uint32_t kClassMss = 37;
  static constexpr uint32_t kClassCce = 38;
  static constexpr uint32_t kClassScnb = 39;
  static constexpr uint32_t kClassReservedCommand = 40;

  static constexpr uint32_t kClassUnknownCode = 41;
  static constexpr uint32_t kClassUnsupportedFormat = 42;
  static constexpr uint32_t kClassUnsupportedDelay = 43;
  static constexpr uint32_t kClassLongScan = 44;

  static constexpr uint32_t kClassFirstState = 45;
  static constexpr uint32_t kClassInstruction = kClassFirstState + kTapStates;
  static constexpr uint32_t kClassData = kClassInstruction + 1;
  static constexpr uint32_t kClassInstructionHex = kClassInstruction + 2;
  static constexpr uint32_t kClassDataHex = kClassInstruction + 3;
  static constexpr uint32_t kClassIncompleteShift = kClassInstruction + 4;
  static constexpr uint32_t kClassBit = kClassInstruction + 5;

  static constexpr TapIds kTapIds{.rows = {.state = kRowState,
                                           .tdi = kRowTdi,
                                           .tdo = kRowTdo,
                                           .tdiHex = kRowTdiHex,
                                           .tdoHex = kRowTdoHex,
                                           .tdiBits = kRowTdiBits,
                                           .tdoBits = kRowTdoBits,
                                           .errors = kRowErrors},
                                  .classes = {.firstState = kClassFirstState,
                                              .instruction = kClassInstruction,
                                              .data = kClassData,
                                              .instructionHex = kClassInstructionHex,
                                              .dataHex = kClassDataHex,
                                              .incompleteShift = kClassIncompleteShift,
                                              .bit = kClassBit}};

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
