/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeSpmi final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFrames = 1;
  static constexpr uint32_t kRowOperations = 2;
  static constexpr uint32_t kRowBus = 3;
  static constexpr uint32_t kRowErrors = 4;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassAddress = 1;
  static constexpr uint32_t kClassRegisterZeroWrite = 2;
  static constexpr uint32_t kClassRegisterWrite = 3;
  static constexpr uint32_t kClassRegisterRead = 4;
  static constexpr uint32_t kClassExtendedWrite = 5;
  static constexpr uint32_t kClassExtendedRead = 6;
  static constexpr uint32_t kClassLongWrite = 7;
  static constexpr uint32_t kClassLongRead = 8;
  static constexpr uint32_t kClassReset = 9;
  static constexpr uint32_t kClassSleep = 10;
  static constexpr uint32_t kClassShutdown = 11;
  static constexpr uint32_t kClassWakeup = 12;
  static constexpr uint32_t kClassAuthenticate = 13;
  static constexpr uint32_t kClassControllerRead = 14;
  static constexpr uint32_t kClassControllerWrite = 15;
  static constexpr uint32_t kClassTransferOwnership = 16;
  static constexpr uint32_t kClassControllerDescriptorRead = 17;
  static constexpr uint32_t kClassTargetDescriptorRead = 18;
  static constexpr uint32_t kClassByteCount = 19;
  static constexpr uint32_t kClassRegister = 20;
  static constexpr uint32_t kClassRegisterHigh = 21;
  static constexpr uint32_t kClassRegisterLow = 22;
  static constexpr uint32_t kClassData = 23;
  static constexpr uint32_t kClassReadData = 24;
  static constexpr uint32_t kClassParity = 25;
  static constexpr uint32_t kClassBusPark = 26;
  static constexpr uint32_t kClassAck = 27;
  static constexpr uint32_t kClassNack = 28;
  static constexpr uint32_t kClassSequenceStart = 29;
  static constexpr uint32_t kClassAlertRequest = 30;
  static constexpr uint32_t kClassSecondaryRequest = 31;
  static constexpr uint32_t kClassWrongCommandParity = 32;
  static constexpr uint32_t kClassWrongAddressParity = 33;
  static constexpr uint32_t kClassWrongDataParity = 34;
  static constexpr uint32_t kClassNoResponse = 35;
  static constexpr uint32_t kClassSequenceCut = 36;
  static constexpr uint32_t kClassUnknownCommand = 37;
  static constexpr uint32_t kClassWrongBusPark = 38;
  static constexpr uint32_t kClassFirstOperation = 48;

  static constexpr uint32_t operationOf(uint32_t commandClass) {
    return kClassFirstOperation + (commandClass - kClassRegisterZeroWrite);
  }

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
