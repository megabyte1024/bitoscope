/*
 * SPDX-License-Identifier: MIT
 */

#include "swim_line.h"

#include <algorithm>

#include "native_swim.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMilliHzOfOneSamplePerUs = 1'000'000'000;
constexpr uint32_t kClocksOfSync = 128;
constexpr uint32_t kLowSpeedPeriod = 22;
constexpr uint32_t kHighSpeedPeriod = 10;
constexpr uint32_t kLowSpeedZero = 20;
constexpr uint32_t kHighSpeedZero = 8;

}

SwimTimes::SwimTimes(uint64_t sampleRateMilliHz) {
  const auto us = [sampleRateMilliHz](uint64_t microseconds) {
    return microseconds * sampleRateMilliHz / kMilliHzOfOneSamplePerUs;
  };
  const auto ns = [sampleRateMilliHz](uint64_t nanoseconds) {
    return nanoseconds * sampleRateMilliHz / (kMilliHzOfOneSamplePerUs * 1000);
  };
  shortestSync = us(8);
  longestSync = us(40);
  longestEntryLow = us(1000);
  entryPeriodLow = us(750);
  entryPeriodHigh = us(1250);
  halfPeriodLow = us(375);
  halfPeriodHigh = us(625);
  entryWait = us(2000);
  proofAge = us(100);
  shortestShort = ns(100);
  longestShort = ns(550);
  frames = {.bitTimeout = us(1000), .operationTimeout = us(10'000), .proofSpan = us(5000), .commandRest = us(100)};
  lateness = us(12'000);
}

SwimLine::SwimLine(const SwimTimes& times, plugin::Annotations& out)
    : times_(times), out_(out), frames_(times.frames, out) {}

void SwimLine::start(bool level) {
  low_ = !level;
  fellAt_ = 0;
}

void SwimLine::change(uint64_t at, bool level) {
  advance(at);
  low_ = !level;
  if (!level) {
    closeBit(at);
    fellAt_ = at;
    fallSeen_ = true;
    return;
  }
  if (fallSeen_) rise({fellAt_, at});
}

void SwimLine::advance(uint64_t position) {
  if (openBit_ && !low_ && position >= openBit_->end) closeBit(openBit_->end);
  if (!low_) forgetEntry(position);
  while (numUnproven_ > 0 && position - unproven_[0].fall > times_.proofAge) {
    std::copy(unproven_.begin() + 1, unproven_.begin() + numUnproven_, unproven_.begin());
    --numUnproven_;
  }
  frames_.advance(position);
}

uint64_t SwimLine::oldestOpenAt(uint64_t position) {
  advance(position);
  uint64_t oldest = frames_.oldestOpen();
  const auto isOpenFrom = [&oldest](uint64_t begin) { oldest = (std::min)(oldest, begin); };
  if (low_ && fallSeen_ && position - fellAt_ <= times_.longestEntryLow) isOpenFrom(fellAt_);
  if (openBit_) isOpenFrom(openBit_->pulse.fall);
  if (held_) isOpenFrom(held_->fall);
  if (numEntry_ > 0) isOpenFrom(entry_[0].fall);
  if (numUnproven_ > 0) isOpenFrom(unproven_[0].fall);
  return oldest;
}

void SwimLine::finish(uint64_t end) {
  advance(end);
  closeBit(end);
  releaseHeld();
}

void SwimLine::forgetEntry(uint64_t position) {
  uint64_t last = held_ ? held_->rise : 0;
  if (numEntry_ > 0) last = (std::max)(last, entry_[numEntry_ - 1].rise);
  if (position - last <= times_.entryWait) return;
  numEntry_ = 0;
  releaseHeld();
}

void SwimLine::rise(const Pulse& pulse) {
  if (pulse.width() > times_.longestSync) {
    entryPulse(pulse);
    return;
  }
  numEntry_ = 0;
  if (pulse.width() >= times_.shortestSync) {
    syncPulse(pulse);
  } else {
    bitPulse(pulse);
  }
}

void SwimLine::entryPulse(const Pulse& pulse) {
  if (pulse.width() > times_.longestEntryLow) {
    numEntry_ = 0;
    releaseHeld();
    return;
  }
  if (numEntry_ == kEntryPulses) {
    std::copy(entry_.begin() + 1, entry_.end(), entry_.begin());
    --numEntry_;
  }
  entry_[numEntry_++] = pulse;
  if (!entryMatches()) return;
  uint64_t begin = entry_[0].fall;
  if (held_ && begin - held_->rise <= times_.entryWait) {
    begin = held_->fall;
    held_.reset();
  }
  releaseHeld();
  frames_.cut({pulse.fall, pulse.rise});
  out_.emit(begin, pulse.rise, NativeSwim::kRowControl, NativeSwim::kClassEntry, 0);
  numEntry_ = 0;
  expectSync_ = true;
  periodClocks_ = kLowSpeedPeriod;
}

bool SwimLine::entryMatches() const {
  if (numEntry_ < kEntryPulses) return false;
  for (size_t i = 1; i < kEntryPulses; ++i) {
    const uint64_t period = entry_[i].fall - entry_[i - 1].fall;
    const bool first = i <= kEntryPulses / 2;
    if (period < (first ? times_.entryPeriodLow : times_.halfPeriodLow)) return false;
    if (period > (first ? times_.entryPeriodHigh : times_.halfPeriodHigh)) return false;
  }
  return true;
}

void SwimLine::syncPulse(const Pulse& pulse) {
  numUnproven_ = 0;
  periodClocks_ = kLowSpeedPeriod;
  clocks128_ = pulse.width();
  if (expectSync_) {
    expectSync_ = false;
    control(pulse, NativeSwim::kClassSync);
    return;
  }
  if (held_ && pulse.fall - held_->rise <= times_.entryWait) {
    releaseHeld();
    control(pulse, NativeSwim::kClassSync);
    return;
  }
  releaseHeld();
  frames_.cut({pulse.fall, pulse.rise});
  held_ = pulse;
}

void SwimLine::control(const Pulse& pulse, uint32_t cls) {
  out_.emit(pulse.fall, pulse.rise, NativeSwim::kRowControl, cls, 0);
}

void SwimLine::releaseHeld() {
  if (!held_) return;
  control(*held_, NativeSwim::kClassReset);
  held_.reset();
}

void SwimLine::bitPulse(const Pulse& pulse) {
  releaseHeld();
  expectSync_ = false;
  if (clocks128_ == 0) {
    collect(pulse);
  } else {
    classify(pulse);
  }
}

void SwimLine::collect(const Pulse& pulse) {
  if (numUnproven_ == kUnproven) {
    std::copy(unproven_.begin() + 1, unproven_.end(), unproven_.begin());
    --numUnproven_;
  }
  unproven_[numUnproven_++] = pulse;
  if (!proveClock()) return;
  const size_t count = numUnproven_;
  numUnproven_ = 0;
  for (size_t i = 0; i < count; ++i) {
    closeBit(unproven_[i].fall);
    classify(unproven_[i]);
  }
}

bool SwimLine::proveClock() {
  const auto last = unproven_.begin() + numUnproven_;
  for (auto s = unproven_.begin(); s != last; ++s) {
    const uint64_t shortWidth = s->width();
    if (shortWidth < times_.shortestShort || shortWidth > times_.longestShort) continue;
    for (auto l = unproven_.begin(); l != last; ++l) {
      const uint64_t longWidth = l->width();
      const bool highSpeed = longWidth * 2 >= shortWidth * 6 && longWidth * 2 <= shortWidth * 11;
      const bool lowSpeed = longWidth >= shortWidth * 7 && longWidth <= shortWidth * 13;
      if (!highSpeed && !lowSpeed) continue;
      clocks128_ = longWidth * kClocksOfSync / (highSpeed ? kHighSpeedZero : kLowSpeedZero);
      return true;
    }
  }
  return false;
}

void SwimLine::classify(const Pulse& pulse) {
  const uint64_t scaled = pulse.width() * 256;
  const auto atMost = [&](uint64_t halfClocks) { return scaled <= halfClocks * clocks128_; };
  const bool tooShort = pulse.width() * kClocksOfSync < clocks128_;
  if (tooShort || !atMost(56)) {
    frames_.broken({pulse.fall, pulse.rise});
    return;
  }
  const bool one = atMost(9);
  if (!one) periodClocks_ = atMost(26) ? kHighSpeedPeriod : kLowSpeedPeriod;
  const uint64_t period = (periodClocks_ * clocks128_ + kClocksOfSync / 2) / kClocksOfSync;
  openBit_ = OpenBit{pulse, (std::max)(pulse.rise, pulse.fall + period), one};
}

void SwimLine::closeBit(uint64_t limit) {
  if (!openBit_) return;
  const OpenBit bit = *openBit_;
  openBit_.reset();
  const uint64_t end = (std::min)(bit.end, (std::max)(limit, bit.pulse.rise));
  out_.emit(bit.pulse.fall, end, NativeSwim::kRowBits, NativeSwim::kClassBit, bit.value ? 1 : 0);
  frames_.bit({.begin = bit.pulse.fall, .end = end, .value = bit.value});
}

}
