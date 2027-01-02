/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeUsb final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowBits = 0;
  static constexpr uint32_t kRowFields = 1;
  static constexpr uint32_t kRowPackets = 2;
  static constexpr uint32_t kRowTransactions = 3;
  static constexpr uint32_t kRowRequests = 4;
  static constexpr uint32_t kRowBus = 5;
  static constexpr uint32_t kRowErrors = 6;

  static constexpr uint32_t kClassBit = 0;
  static constexpr uint32_t kClassSync = 1;
  static constexpr uint32_t kClassAddress = 2;
  static constexpr uint32_t kClassEndpoint = 3;
  static constexpr uint32_t kClassFrame = 4;
  static constexpr uint32_t kClassByte = 5;
  static constexpr uint32_t kClassCrc5 = 6;
  static constexpr uint32_t kClassCrc16 = 7;
  static constexpr uint32_t kClassEndOfPacket = 8;
  static constexpr uint32_t kClassPacket = 9;
  static constexpr uint32_t kClassTransaction = 10;
  static constexpr uint32_t kClassRequest = 11;
  static constexpr uint32_t kClassDescriptor = 12;
  static constexpr uint32_t kClassDone = 13;
  static constexpr uint32_t kClassStalled = 14;
  static constexpr uint32_t kClassReset = 15;
  static constexpr uint32_t kClassSuspend = 16;
  static constexpr uint32_t kClassResume = 17;
  static constexpr uint32_t kClassKeepAlive = 18;
  static constexpr uint32_t kClassWrongCrc5 = 19;
  static constexpr uint32_t kClassWrongCrc16 = 20;
  static constexpr uint32_t kClassStuffingError = 21;
  static constexpr uint32_t kClassWrongPidCheck = 22;
  static constexpr uint32_t kClassReservedPid = 23;
  static constexpr uint32_t kClassWrongLength = 24;
  static constexpr uint32_t kClassIncompleteByte = 25;
  static constexpr uint32_t kClassWrongEndOfPacket = 26;
  static constexpr uint32_t kClassPacketCut = 27;
  static constexpr uint32_t kClassSe1 = 28;
  static constexpr uint32_t kClassPid = 64;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  uint64_t lateSamples(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
