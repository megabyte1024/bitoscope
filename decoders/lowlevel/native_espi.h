/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeEspi final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowFields = 0;
  static constexpr uint32_t kRowTransactions = 1;
  static constexpr uint32_t kRowWires = 2;
  static constexpr uint32_t kRowPost = 3;
  static constexpr uint32_t kRowStatus = 4;
  static constexpr uint32_t kRowBus = 5;
  static constexpr uint32_t kRowErrors = 6;

  static constexpr uint32_t kClassCommand = 0;
  static constexpr uint32_t kClassTransaction = 20;
  static constexpr uint32_t kCommands = 20;

  static constexpr uint32_t kClassAccept = 40;
  static constexpr uint32_t kClassDefer = 41;
  static constexpr uint32_t kClassNonFatal = 42;
  static constexpr uint32_t kClassFatal = 43;
  static constexpr uint32_t kClassNoResponse = 44;
  static constexpr uint32_t kClassUnknownResponse = 45;
  static constexpr uint32_t kClassUnknownCommand = 46;
  static constexpr uint32_t kClassUnknownCycleType = 47;

  static constexpr uint32_t kClassMemoryRead32 = 50;
  static constexpr uint32_t kClassMemoryRead64 = 51;
  static constexpr uint32_t kClassMemoryWrite32 = 52;
  static constexpr uint32_t kClassMemoryWrite64 = 53;
  static constexpr uint32_t kClassMessage = 54;
  static constexpr uint32_t kClassMessageData = 55;
  static constexpr uint32_t kClassCompletion = 56;
  static constexpr uint32_t kClassCompletionData = 57;
  static constexpr uint32_t kClassCompletionFailed = 58;
  static constexpr uint32_t kClassOobMessage = 59;
  static constexpr uint32_t kClassFlashRead = 60;
  static constexpr uint32_t kClassFlashWrite = 61;
  static constexpr uint32_t kClassFlashErase = 62;
  static constexpr uint32_t kClassRpmcFirst = 63;
  static constexpr uint32_t kClassRpmcSecond = 64;

  static constexpr uint32_t kClassTag = 70;
  static constexpr uint32_t kClassLength = 71;
  static constexpr uint32_t kClassAddress16 = 72;
  static constexpr uint32_t kClassAddress32 = 73;
  static constexpr uint32_t kClassAddress64 = 74;
  static constexpr uint32_t kClassData = 75;
  static constexpr uint32_t kClassMessageCode = 76;
  static constexpr uint32_t kClassMessageBytes = 77;
  static constexpr uint32_t kClassWireCount = 78;
  static constexpr uint32_t kClassWireIndex = 79;
  static constexpr uint32_t kClassWireData = 80;
  static constexpr uint32_t kClassStatus = 81;
  static constexpr uint32_t kClassCrc = 82;
  static constexpr uint32_t kClassTar = 83;
  static constexpr uint32_t kClassRegisterAddress = 84;

  static constexpr uint32_t kClassDeviceId = 90;
  static constexpr uint32_t kClassGeneral = 91;
  static constexpr uint32_t kClassChannel0 = 92;
  static constexpr uint32_t kClassChannel1 = 93;
  static constexpr uint32_t kClassChannel2 = 94;
  static constexpr uint32_t kClassChannel3 = 95;
  static constexpr uint32_t kClassChannel3Second = 96;
  static constexpr uint32_t kClassChannel3Third = 97;
  static constexpr uint32_t kClassChannel3Fourth = 98;
  static constexpr uint32_t kClassPlatformRegister = 99;
  static constexpr uint32_t kClassReservedRegister = 100;

  static constexpr uint32_t kClassStatusWords = 110;

  static constexpr uint32_t kClassFirstSystemWire = 120;
  static constexpr uint32_t systemWireClass(uint32_t index, uint32_t bit) {
    return kClassFirstSystemWire + (index - 2) * 4 + bit;
  }
  static constexpr uint32_t kClassIrqHigh = 150;
  static constexpr uint32_t kClassIrqLow = 151;
  static constexpr uint32_t kClassOtherWire = 152;

  static constexpr uint32_t kClassPostCode = 160;

  static constexpr uint32_t kClassAlertIo = 170;
  static constexpr uint32_t kClassAlertPin = 171;
  static constexpr uint32_t kClassResetAsserted = 172;
  static constexpr uint32_t kClassResetReleased = 173;

  static constexpr uint32_t kClassWrongCommandCrc = 180;
  static constexpr uint32_t kClassWrongResponseCrc = 181;
  static constexpr uint32_t kClassTransactionCut = 182;
  static constexpr uint32_t kClassLinesMissing = 183;
  static constexpr uint32_t kClassErrorFatal = 184;
  static constexpr uint32_t kClassErrorNonFatal = 185;
  static constexpr uint32_t kClassErrorNoResponse = 186;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
