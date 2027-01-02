/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeRffe final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFrames = 1;
  static constexpr uint32_t kRowOperations = 2;
  static constexpr uint32_t kRowBus = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassTarget = 1;
  static constexpr uint32_t kClassBroadcast = 2;
  static constexpr uint32_t kClassRegisterZeroWrite = 3;
  static constexpr uint32_t kClassRegisterWrite = 4;
  static constexpr uint32_t kClassRegisterRead = 5;
  static constexpr uint32_t kClassExtendedWrite = 6;
  static constexpr uint32_t kClassExtendedRead = 7;
  static constexpr uint32_t kClassLongWrite = 8;
  static constexpr uint32_t kClassLongRead = 9;
  static constexpr uint32_t kClassMaskedWrite = 10;
  static constexpr uint32_t kClassByteCount = 11;
  static constexpr uint32_t kClassRegister = 12;
  static constexpr uint32_t kClassRegisterHigh = 13;
  static constexpr uint32_t kClassRegisterLow = 14;
  static constexpr uint32_t kClassData = 15;
  static constexpr uint32_t kClassReadData = 16;
  static constexpr uint32_t kClassMask = 17;
  static constexpr uint32_t kClassParity = 18;
  static constexpr uint32_t kClassBusPark = 19;
  static constexpr uint32_t kClassSequenceStart = 20;
  static constexpr uint32_t kClassWrongCommandParity = 21;
  static constexpr uint32_t kClassWrongAddressParity = 22;
  static constexpr uint32_t kClassWrongDataParity = 23;
  static constexpr uint32_t kClassNoResponse = 24;
  static constexpr uint32_t kClassSequenceCut = 25;
  static constexpr uint32_t kClassUnknownCommand = 26;
  static constexpr uint32_t kClassWrongBusPark = 27;
  static constexpr uint32_t kClassFirstOperation = 32;

  static constexpr uint32_t operationOf(uint32_t commandClass) {
    return kClassFirstOperation + (commandClass - kClassRegisterZeroWrite);
  }

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
