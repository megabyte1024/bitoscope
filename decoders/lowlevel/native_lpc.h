/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeLpc final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowFields = 0;
  static constexpr uint32_t kRowCycles = 1;
  static constexpr uint32_t kRowPost = 2;
  static constexpr uint32_t kRowErrors = 3;

  static constexpr uint32_t kClassStart = 0;
  static constexpr uint32_t kClassGrantZero = 1;
  static constexpr uint32_t kClassGrantOne = 2;
  static constexpr uint32_t kClassTpmStart = 3;
  static constexpr uint32_t kClassFirmwareReadStart = 4;
  static constexpr uint32_t kClassFirmwareWriteStart = 5;
  static constexpr uint32_t kClassStop = 6;
  static constexpr uint32_t kClassReservedStart = 7;
  static constexpr uint32_t kClassIoReadType = 8;
  static constexpr uint32_t kClassIoWriteType = 9;
  static constexpr uint32_t kClassMemoryReadType = 10;
  static constexpr uint32_t kClassMemoryWriteType = 11;
  static constexpr uint32_t kClassDmaReadType = 12;
  static constexpr uint32_t kClassDmaWriteType = 13;
  static constexpr uint32_t kClassReservedType = 14;
  static constexpr uint32_t kClassIdsel = 15;
  static constexpr uint32_t kClassAddress16 = 16;
  static constexpr uint32_t kClassAddress28 = 17;
  static constexpr uint32_t kClassAddress32 = 18;
  static constexpr uint32_t kClassSize = 19;
  static constexpr uint32_t kClassChannel = 20;
  static constexpr uint32_t kClassLastChannel = 21;
  static constexpr uint32_t kClassTar = 22;
  static constexpr uint32_t kClassReady = 23;
  static constexpr uint32_t kClassReadyLong = 24;
  static constexpr uint32_t kClassReadyMore = 25;
  static constexpr uint32_t kClassReadyMoreLong = 26;
  static constexpr uint32_t kClassErrorSync = 27;
  static constexpr uint32_t kClassErrorSyncLong = 28;
  static constexpr uint32_t kClassData = 29;
  static constexpr uint32_t kClassReservedSize = 30;
  static constexpr uint32_t kClassReservedSync = 31;
  static constexpr uint32_t kClassReservedChannel = 32;
  static constexpr uint32_t kClassNoSync = 33;
  static constexpr uint32_t kClassSyncError = 34;
  static constexpr uint32_t kClassCycleCut = 35;
  static constexpr uint32_t kClassAbort = 36;

  static constexpr uint32_t kClassIoRead = 40;
  static constexpr uint32_t kClassIoWrite = 41;
  static constexpr uint32_t kClassMemoryRead = 42;
  static constexpr uint32_t kClassMemoryWrite = 43;
  static constexpr uint32_t kClassDmaRead = 44;
  static constexpr uint32_t kClassDmaWrite = 45;
  static constexpr uint32_t kClassFirmwareRead = 46;
  static constexpr uint32_t kClassFirmwareWrite = 47;
  static constexpr uint32_t kClassTpmRead = 48;
  static constexpr uint32_t kClassTpmWrite = 49;
  static constexpr uint32_t kClassMasterIoRead = 50;
  static constexpr uint32_t kClassMasterIoWrite = 51;
  static constexpr uint32_t kClassMasterMemoryRead = 52;
  static constexpr uint32_t kClassMasterMemoryWrite = 53;

  static constexpr uint32_t kClassPostCode = 60;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
