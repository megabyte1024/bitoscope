/*
 * SPDX-License-Identifier: MIT
 */

#include "dshot_line.h"

#include <algorithm>
#include <array>

#include "dshot_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kNanosecondsMilliHz = 1'000'000'000'000;

struct Speed {
  uint32_t kbit;
  uint64_t shortestPeriodNs;
  uint64_t longestPeriodNs;
  uint64_t lowestRateMilliHz;
};

constexpr std::array<Speed, 4> kSpeeds{{{150, 5'333, 8'000, 1'000'000'000},
                                        {300, 2'667, 4'000, 2'000'000'000},
                                        {600, 1'333, 2'000, 4'000'000'000},
                                        {1'200, 667, 1'000, 8'000'000'000}}};

uint64_t samplesBelow(uint64_t rateMilliHz, uint64_t nanoseconds) {
  return rateMilliHz * nanoseconds / kNanosecondsMilliHz;
}

uint64_t samplesAbove(uint64_t rateMilliHz, uint64_t nanoseconds) {
  return (rateMilliHz * nanoseconds + kNanosecondsMilliHz - 1) / kNanosecondsMilliHz;
}

const Speed* speedOf(uint64_t periodSamples, uint64_t rateMilliHz) {
  for (const Speed& s : kSpeeds) {
    const uint64_t scaled = periodSamples * kNanosecondsMilliHz;
    if (scaled >= s.shortestPeriodNs * rateMilliHz && scaled <= s.longestPeriodNs * rateMilliHz) return &s;
  }
  return nullptr;
}

}

DshotTimes::DshotTimes(uint64_t rateMilliHz)
    : rate(rateMilliHz),
      idleRest(samplesAbove(rateMilliHz, 10'000)),
      longestPeriod(samplesAbove(rateMilliHz, 12'000)),
      answerEarliest(samplesBelow(rateMilliHz, 20'000)),
      answerLatest(samplesAbove(rateMilliHz, 50'000)),
      lateness(samplesAbove(rateMilliHz, 250'000)) {}

uint64_t DshotLine::gapAfterPulse() const {
  return frame_.bits() < 2 ? times_.longestPeriod : frame_.firstPeriod() * 3 / 2;
}

void DshotLine::advance(uint64_t position) {
  if (answer_.isOpen()) {
    if (!answer_.isOverAt(position)) return;
    answer_.finish(position);
  }
  if (!isInPulse_ && frame_.bits() > 0 && position - frame_.lastRise() > gapAfterPulse()) closeFrame(position);
  if (position - lastEdge_ >= times_.idleRest) rest();
}

void DshotLine::rest() {
  if (isArmed_ && isIdleHigh_ == isHigh_) return;
  if (hasReadFrame_ && isFrameOpen()) {
    const uint64_t begin = isInPulse_ ? pulseRise_ : frame_.firstRise();
    abandon(begin, lastEdge_ + times_.idleRest, dshot::kClassWrongPulse, 0);
  }
  dropFrame();
  answerFrom_ = 0;
  if (isIdleHigh_ != isHigh_) hasReadFrame_ = false;
  isIdleHigh_ = isHigh_;
  isArmed_ = true;
}

void DshotLine::edge(uint64_t at, bool isHigh) {
  advance(at);
  isHigh_ = isHigh;
  lastEdge_ = at;
  if (answer_.isOpen()) {
    answer_.add(at);
    return;
  }
  if (!isArmed_) return;
  if (isHigh != isIdleHigh_) {
    beginPulse(at);
  } else if (isInPulse_) {
    frame_.addPulse(pulseRise_, at);
    isInPulse_ = false;
  }
}

void DshotLine::beginPulse(uint64_t at) {
  if (answerFrom_ != 0 && at >= answerFrom_ + times_.answerEarliest && at <= answerFrom_ + times_.answerLatest) {
    answerFrom_ = 0;
    answer_.start(at, answerSpan_);
    return;
  }
  answerFrom_ = 0;
  if (frame_.bits() == 1) {
    const uint64_t period = at - frame_.lastRise();
    const Speed* speed = speedOf(period, times_.rate);
    if (speed == nullptr) {
      abandon(frame_.lastRise(), at, dshot::kClassWrongPulse, 0);
      return;
    }
    if (times_.rate < speed->lowestRateMilliHz) {
      abandon(frame_.firstRise(), at, dshot::kClassRateTooLow, speed->kbit);
      return;
    }
  } else if (frame_.bits() > 1) {
    const uint64_t period = at - frame_.lastRise();
    if (period * 4 < frame_.firstPeriod() * 3 || period * 4 > frame_.firstPeriod() * 5) {
      abandon(frame_.lastRise(), at, dshot::kClassWrongPulse, 0);
      return;
    }
    if (frame_.bits() == DshotFrame::kBits) {
      abandon(frame_.firstRise(), at, dshot::kClassTooManyBits, 0);
      return;
    }
  }
  pulseRise_ = at;
  isInPulse_ = true;
}

void DshotLine::closeFrame(uint64_t samples) {
  if (frame_.bits() < 2) {
    abandon(frame_.firstRise(), lastEdge_, dshot::kClassWrongPulse, 0);
    return;
  }
  if (frame_.hasOddPulse()) {
    dropFrame();
    return;
  }
  hasReadFrame_ = true;
  if (frame_.bits() < DshotFrame::kBits) {
    frame_.emitBits(samples);
    out_.emit(frame_.firstRise(), (std::min)(frame_.end(), samples), dshot::kRowErrors, dshot::kClassShortFrame,
              frame_.bits());
  } else {
    frame_.emitWhole(isIdleHigh_, samples);
    if (isIdleHigh_) {
      answerFrom_ = frame_.end();
      answerSpan_ = frame_.span();
    }
  }
  dropFrame();
}

void DshotLine::abandon(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  out_.emit(begin, end, dshot::kRowErrors, cls, value);
  dropFrame();
  isArmed_ = false;
}

void DshotLine::dropFrame() {
  frame_.clear();
  isInPulse_ = false;
}

uint64_t DshotLine::oldestOpenAt(uint64_t position) {
  advance(position);
  if (answer_.isOpen()) return answer_.begin();
  if (frame_.bits() > 0) return frame_.firstRise();
  return isInPulse_ ? pulseRise_ : position;
}

void DshotLine::finish(uint64_t samples) {
  advance(samples);
  if (answer_.isOpen()) {
    answer_.finish(samples);
    return;
  }
  if (!isFrameOpen()) return;
  if (!isInPulse_ && frame_.bits() == DshotFrame::kBits) {
    closeFrame(samples);
    return;
  }
  const uint64_t begin = frame_.bits() > 0 ? frame_.firstRise() : pulseRise_;
  if (frame_.bits() > 1) frame_.emitBits(samples);
  out_.emit(begin, samples, dshot::kRowErrors, dshot::kClassCutFrame, 0);
  dropFrame();
}

}
