/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "itm_packets.h"
#include "trace_byte.h"

namespace bitoscope::decoders_lowlevel {

struct TraceIds {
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
};

struct TraceSettings {
  uint32_t logPort = 0;
  bool showBytes = false;
  uint64_t samplesOfSilence = UINT64_MAX / 2;
};

TraceSettings traceSettingsOf(const plugin::DecodeJob& job);
std::vector<plugin::DecoderOption> traceOptions();
void declareTraceRows(plugin::DecoderDeclaration& d);

class LogLines {
 public:
  LogLines(plugin::Annotations& out, uint64_t samplesOfSilence) : out_(out), samplesOfSilence_(samplesOfSilence) {}

  void add(std::span<const TraceByte> written);
  void noCharacterBefore(uint64_t sample);
  void show();
  uint64_t oldestOpen() const { return text_.empty() ? UINT64_MAX : begin_; }

 private:
  static constexpr size_t kLongestLine = 256;

  void add(const TraceByte& character);

  plugin::Annotations& out_;
  uint64_t samplesOfSilence_;
  uint64_t closesAt_ = UINT64_MAX;
  std::vector<uint8_t> text_;
  uint64_t begin_ = 0;
  uint64_t end_ = 0;
};

class PacketSense {
 public:
  void note(const ItmPacket& packet);
  bool lost() const { return lost_; }
  void restart() { *this = PacketSense(); }

 private:
  static constexpr int kPacketsJudged = 64;
  static constexpr int kSenselessInGoodStream = 3;
  static constexpr int kSenselessInLostStream = 12;

  uint64_t lastPackets_ = 0;
  uint64_t lastUnknownHeader_ = UINT64_MAX;
  int packets_ = 0;
  bool wasGood_ = false;
  bool lost_ = false;
};

class TraceOutput final : public ItmSink {
 public:
  TraceOutput(plugin::Annotations& out, plugin::StreamWriter bytes, const TraceSettings& settings)
      : out_(out), bytes_(bytes), settings_(settings), itm_(*this), lines_(out, settings.samplesOfSilence) {}

  void sourceByte(bool chosen, const TraceByte& byte);
  void pause() { itm_.pause(); }
  void lost();
  void discardUnproven();
  void finish();
  void closeSilentLine(uint64_t reached);
  bool makesSense() const { return !sense_.lost(); }
  uint64_t oldestOpen() const;

  void packet(const ItmPacket& packet) override;

 private:
  plugin::Annotations& out_;
  plugin::StreamWriter bytes_;
  TraceSettings settings_;
  ItmPackets itm_;
  LogLines lines_;
  PacketSense sense_;
};

}
