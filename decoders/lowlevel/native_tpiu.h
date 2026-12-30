/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class NativeTpiu final : public plugin::ProtocolDecoder {
 public:
  static constexpr uint32_t kRowLog = 0;
  static constexpr uint32_t kRowPorts = 1;
  static constexpr uint32_t kRowEvents = 2;
  static constexpr uint32_t kRowTime = 3;
  static constexpr uint32_t kRowErrors = 4;
  static constexpr uint32_t kRowBytes = 5;
  static constexpr uint32_t kRowLines = 6;

  static constexpr uint32_t kClassLog = 0;
  static constexpr uint32_t kClassOverflow = 1;
  static constexpr uint32_t kClassUnknownPacket = 2;
  static constexpr uint32_t kClassNoSync = 3;
  static constexpr uint32_t kClassSyncLost = 4;
  static constexpr uint32_t kClassIncompleteFrame = 5;
  static constexpr uint32_t kClassTimestamp = 6;
  static constexpr uint32_t kClassGlobalTimeLow = 7;
  static constexpr uint32_t kClassGlobalTimeHigh = 8;
  static constexpr uint32_t kClassExceptionEntered = 9;
  static constexpr uint32_t kClassExceptionLeft = 10;
  static constexpr uint32_t kClassExceptionResumed = 11;
  static constexpr uint32_t kClassProgramCounter = 12;
  static constexpr uint32_t kClassAsleep = 13;
  static constexpr uint32_t kClassCounters = 14;
  static constexpr uint32_t kClassByte = 15;
  static constexpr uint32_t kClassOtherByte = 16;
  static constexpr uint32_t kClassProgramCounterHidden = 17;
  static constexpr uint32_t kClassLateTimestamp = 18;
  static constexpr uint32_t kClassLine = 19;
  static constexpr uint32_t kFirstWatchClass = 20;
  static constexpr uint32_t kWatchClassesPerComparator = 5;
  static constexpr uint32_t kComparators = 4;
  static constexpr uint32_t kFirstExceptionClass = 40;
  static constexpr uint32_t kClassMainProgramResumed = kFirstExceptionClass + 2;
  static constexpr uint32_t exceptionClass(uint32_t exception) { return kFirstExceptionClass + 3 * exception; }
  static constexpr uint32_t kClassInterruptEntered = 88;
  static constexpr uint32_t kClassInterruptLeft = 89;
  static constexpr uint32_t kClassInterruptResumed = 90;
  static constexpr uint32_t kFirstPortClass = 100;
  static constexpr uint32_t kPorts = 32;

  plugin::DecoderDeclaration declaration() const override;
  std::expected<void, std::string> check(const plugin::DecodeJob& job) const override;
  std::expected<void, std::string> decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                          plugin::Annotations& out) override;
};

}
