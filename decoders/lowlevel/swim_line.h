/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "swim_frames.h"

namespace bitoscope::decoders_lowlevel {

struct SwimTimes {
  explicit SwimTimes(uint64_t sampleRateMilliHz);

  uint64_t shortestSync = 0;
  uint64_t longestSync = 0;
  uint64_t longestEntryLow = 0;
  uint64_t entryPeriodLow = 0;
  uint64_t entryPeriodHigh = 0;
  uint64_t halfPeriodLow = 0;
  uint64_t halfPeriodHigh = 0;
  uint64_t entryWait = 0;
  uint64_t proofAge = 0;
  uint64_t shortestShort = 0;
  uint64_t longestShort = 0;
  uint64_t lateness = 0;
  SwimFrameTimes frames;
};

class SwimLine {
 public:
  SwimLine(const SwimTimes& times, plugin::Annotations& out);
  SwimLine(const SwimLine&) = delete;
  SwimLine& operator=(const SwimLine&) = delete;

  void start(bool level);
  void change(uint64_t at, bool level);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t end);

 private:
  struct Pulse {
    uint64_t fall = 0;
    uint64_t rise = 0;
    uint64_t width() const { return rise - fall; }
  };
  struct OpenBit {
    Pulse pulse;
    uint64_t end = 0;
    bool value = false;
  };

  static constexpr size_t kEntryPulses = 8;
  static constexpr size_t kUnproven = 8;

  void advance(uint64_t position);
  void forgetEntry(uint64_t position);
  void rise(const Pulse& pulse);
  void entryPulse(const Pulse& pulse);
  bool entryMatches() const;
  void syncPulse(const Pulse& pulse);
  void bitPulse(const Pulse& pulse);
  void collect(const Pulse& pulse);
  bool proveClock();
  void classify(const Pulse& pulse);
  void closeBit(uint64_t limit);
  void releaseHeld();
  void control(const Pulse& pulse, uint32_t cls);

  const SwimTimes times_;
  plugin::Annotations& out_;
  SwimFrames frames_;

  bool low_ = false;
  bool fallSeen_ = false;
  uint64_t fellAt_ = 0;

  uint64_t clocks128_ = 0;
  uint32_t periodClocks_ = 22;
  std::optional<OpenBit> openBit_;

  std::array<Pulse, kUnproven> unproven_{};
  size_t numUnproven_ = 0;

  std::optional<Pulse> held_;
  std::array<Pulse, kEntryPulses> entry_{};
  size_t numEntry_ = 0;
  bool expectSync_ = false;
};

}
