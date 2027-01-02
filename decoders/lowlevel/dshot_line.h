/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "bitoscope_decoder_cpp.h"
#include "dshot_answer.h"
#include "dshot_frame.h"

namespace bitoscope::decoders_lowlevel {

struct DshotTimes {
  explicit DshotTimes(uint64_t rateMilliHz);

  uint64_t rate;
  uint64_t idleRest;
  uint64_t longestPeriod;
  uint64_t answerEarliest;
  uint64_t answerLatest;
  uint64_t lateness;
};

class DshotLine {
 public:
  DshotLine(const DshotTimes& times, plugin::Annotations& out)
      : times_(times), frame_(out), answer_(out), out_(out) {}
  DshotLine(const DshotLine&) = delete;
  DshotLine& operator=(const DshotLine&) = delete;

  void start(bool isHigh) { isHigh_ = isHigh; }
  void edge(uint64_t at, bool isHigh);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  void advance(uint64_t position);
  void rest();
  void beginPulse(uint64_t at);
  void closeFrame(uint64_t samples);
  void abandon(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value);
  void dropFrame();
  bool isFrameOpen() const { return isInPulse_ || frame_.bits() > 0; }
  uint64_t gapAfterPulse() const;

  const DshotTimes times_;
  DshotFrame frame_;
  DshotAnswer answer_;
  plugin::Annotations& out_;
  uint64_t lastEdge_ = 0;
  uint64_t pulseRise_ = 0;
  uint64_t answerFrom_ = 0;
  uint64_t answerSpan_ = 0;
  bool isHigh_ = false;
  bool isIdleHigh_ = false;
  bool isArmed_ = false;
  bool isInPulse_ = false;
  bool hasReadFrame_ = false;
};

}
