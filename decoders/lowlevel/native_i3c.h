/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeI3c final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowBytes = 1;
  static constexpr uint32_t kRowOperations = 2;
  static constexpr uint32_t kRowBus = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassAddressWrite = 1;
  static constexpr uint32_t kClassAddressRead = 2;
  static constexpr uint32_t kClassAck = 3;
  static constexpr uint32_t kClassNack = 4;
  static constexpr uint32_t kClassDataWrite = 5;
  static constexpr uint32_t kClassDataRead = 6;
  static constexpr uint32_t kClassParityBit = 7;
  static constexpr uint32_t kClassMoreData = 8;
  static constexpr uint32_t kClassEndOfData = 9;
  static constexpr uint32_t kClassNinthBit = 10;
  static constexpr uint32_t kClassCommand = 11;
  static constexpr uint32_t kClassVendorCommand = 12;
  static constexpr uint32_t kClassDefiningByte = 13;
  static constexpr uint32_t kClassProvisionedId = 14;
  static constexpr uint32_t kClassBcr = 15;
  static constexpr uint32_t kClassDcr = 16;
  static constexpr uint32_t kClassDynamicAddress = 17;
  static constexpr uint32_t kClassOperation = 18;
  static constexpr uint32_t kClassStart = 19;
  static constexpr uint32_t kClassStartRepeat = 20;
  static constexpr uint32_t kClassStop = 21;
  static constexpr uint32_t kClassInterrupt = 22;
  static constexpr uint32_t kClassInterruptOrRead = 23;
  static constexpr uint32_t kClassHotJoin = 24;
  static constexpr uint32_t kClassRoleRequest = 25;
  static constexpr uint32_t kClassHdrEntry = 26;
  static constexpr uint32_t kClassHdrRestart = 27;
  static constexpr uint32_t kClassHdrExit = 28;
  static constexpr uint32_t kClassTargetReset = 29;
  static constexpr uint32_t kClassWrongParity = 30;
  static constexpr uint32_t kClassNoAck = 31;
  static constexpr uint32_t kClassCut = 32;
  static constexpr uint32_t kClassUnknownCommand = 33;
  static constexpr uint32_t kClassNamedCommand = 64;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
