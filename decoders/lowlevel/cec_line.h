/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "bitoscope_decoder_cpp.h"
#include "cec_frames.h"

namespace bitoscope::decoders_lowlevel {

struct CecSpan {
  uint64_t shortest = 0;
  uint64_t longest = 0;

  bool holds(uint64_t samples) const { return samples >= shortest && samples <= longest; }
};

struct CecTimes {
  explicit CecTimes(uint64_t rateMilliHz);

  CecSpan startLow{};
  CecSpan startPeriod{};
  CecSpan one{};
  CecSpan zero{};
  CecSpan period{};
  CecSpan notification{};
  uint64_t nominalPeriod = 0;
  uint64_t startGivenUp = 0;
  uint64_t retryWithin = 0;
  uint64_t lateness = 0;
};

class CecLine {
 public:
  CecLine(const CecTimes& times, plugin::Annotations& out) : times_(times), frames_(times.retryWithin, out), out_(out) {}
  CecLine(const CecLine&) = delete;
  CecLine& operator=(const CecLine&) = delete;

  void start(bool isHigh) { isHigh_ = isHigh; }
  void edge(uint64_t at, bool isHigh);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples) { advance(samples); }

 private:
  enum class State : uint8_t { idle, startHigh, bitLow, bitHigh, earlyLow };

  void advance(uint64_t position);
  void fall(uint64_t at);
  void rise(uint64_t at);
  void startEnds(uint64_t at);
  void bitEnds(uint64_t at);
  void lowEnds(uint64_t at);
  void takeBit(uint64_t end);
  void breakOff(uint64_t begin, uint64_t end, CecClass cls);

  const CecTimes times_;
  CecFrames frames_;
  plugin::Annotations& out_;
  State state_ = State::idle;
  uint64_t startFall_ = 0;
  uint64_t fall_ = 0;
  uint64_t earlyFall_ = 0;
  bool value_ = false;
  bool isHigh_ = true;
  bool hasFallen_ = false;
};

}
