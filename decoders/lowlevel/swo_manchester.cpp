/*
 * SPDX-License-Identifier: MIT
 */

#include "swo_manchester.h"

#include <algorithm>
#include <cstdint>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kOne = kSwoSamplesFraction;

int64_t beyondOneSample(int64_t difference) {
  const auto sample = static_cast<int64_t>(kOne);
  return difference > sample ? difference - sample : difference < -sample ? difference + sample : 0;
}

bool isNearRate(uint64_t bit, uint64_t known) { return 5 * (bit > known ? bit - known : known - bit) <= known; }

}

void SwoManchester::start(bool level) {
  level_ = level;
  if (level) state_ = State::idle;
}

void SwoManchester::edge(uint64_t at, bool level) {
  advance(at);
  held_.release(at);
  level_ = level;
  if (!level) lowSince_ = at;
  switch (state_) {
    case State::idle:
      if (!level) break;
      state_ = State::startHigh;
      begin_ = at;
      bytesEnd_ = at;
      restBefore_ = at - lowSince_;
      break;
    case State::startHigh: startFalls(at); break;
    case State::startLow: startRises(at); break;
    case State::bits: bitEdge(at, level); break;
  }
}

void SwoManchester::advance(uint64_t position) {
  if (state_ != State::idle && position > deadline()) {
    if (state_ == State::bits && !level_) {
      endPacket();
    } else {
      fail(deadline());
    }
  }
  held_.releaseIfOver(position);
}

void SwoManchester::finish(uint64_t samples) {
  advance(samples);
  held_.release(samples);
}

uint64_t SwoManchester::oldestOpen() const {
  const uint64_t held = held_.oldestOpen();
  if (state_ == State::idle) return held;
  return (std::min)(held, state_ == State::bits ? (std::min)(bytesEnd_, lastMid_) : bytesEnd_);
}

uint64_t SwoManchester::restingUntil(uint64_t position) const {
  return state_ == State::idle && !level_ ? (std::min)(position, held_.oldestOpen()) : 0;
}

uint64_t SwoManchester::deadline() const {
  switch (state_) {
    case State::startHigh: return begin_ + (given_ != 0 ? swoWholeSamples(given_) + 1 : longestStart_);
    case State::startLow:
      return fall_ + (given_ != 0 ? swoWholeSamples(given_ * 3 / 2) + 1 : 4 * (fall_ - begin_) + 1);
    case State::bits: {
      const int64_t latest = static_cast<int64_t>(bit_ * 5 / 4) + midShift_ - shiftOf(!level_);
      return lastMid_ + swoWholeSamples(static_cast<uint64_t>((std::max)(latest, int64_t{0})));
    }
    case State::idle: break;
  }
  return UINT64_MAX;
}

bool SwoManchester::isTrusted(uint64_t restNeeded) const { return inStep_ || restBefore_ > restNeeded; }

void SwoManchester::startFalls(uint64_t at) {
  const uint64_t high = (at - begin_) * kOne;
  if (given_ != 0 && (10 * high < 3 * given_ || 10 * high > 8 * given_ + 10 * kOne)) return fail(at);
  fall_ = at;
  state_ = State::startLow;
}

uint64_t SwoManchester::bitOfStart(uint64_t high, uint64_t low) const {
  const uint64_t ifOneFollows = (high + low) * kOne;
  const uint64_t ifZeroFollows = ifOneFollows * 2 / 3;
  if (isNearRate(ifOneFollows, lastBit_)) return ifOneFollows;
  if (isNearRate(ifZeroFollows, lastBit_)) return ifZeroFollows;
  return 2 * low < 3 * high ? ifOneFollows : ifZeroFollows;
}

void SwoManchester::startRises(uint64_t at) {
  const uint64_t high = fall_ - begin_;
  const uint64_t low = at - fall_;
  bit_ = given_ != 0 ? given_ : bitOfStart(high, low);
  sink_.bitTime(bit_);
  trusted_ = isTrusted(swoWholeSamples(bit_ * 5 / 4));
  const auto half = static_cast<int64_t>(bit_ / 2);
  const auto high1 = static_cast<int64_t>(high * kOne);
  difference_ = std::clamp(beyondOneSample(half - high1), -half / 2, half / 2);
  state_ = State::bits;
  lastMid_ = fall_;
  midShift_ = shiftOf(false);
  boundary_ = false;
  count_ = 0;
  value_ = 0;
  bitEdge(at, true);
}

void SwoManchester::bitEdge(uint64_t at, bool level) {
  const int64_t measured = static_cast<int64_t>((at - lastMid_) * kOne) + shiftOf(level) - midShift_;
  const auto since = static_cast<uint64_t>((std::max)(measured, int64_t{0}));
  if (4 * since < 3 * bit_) {
    if (boundary_) return fail(at);
    boundary_ = true;
    return;
  }
  addBit(at, !level);
  lastMid_ = at;
  midShift_ = shiftOf(level);
  boundary_ = false;
  bit_ = bit_ - bit_ / 4 + since / 4;
}

void SwoManchester::addBit(uint64_t mid, bool one) {
  const uint64_t half = swoWholeSamples(bit_ / 2);
  if (count_ % 8 == 0) {
    byteBegin_ = (std::max)(mid - (std::min)(mid, half), bytesEnd_);
    value_ = 0;
  }
  value_ = static_cast<uint8_t>(value_ | (one ? 1u : 0u) << (count_ % 8));
  if (++count_ % 8 != 0) return;
  bytesEnd_ = mid + half;
  if (trusted_) held_.byte({byteBegin_, bytesEnd_, value_});
}

void SwoManchester::endPacket() {
  const uint64_t end = lastMid_ + swoWholeSamples(bit_ * 3 / 2);
  state_ = State::idle;
  inStep_ = count_ != 0 && count_ % 8 == 0;
  if (inStep_) lastBit_ = bit_;
  if (inStep_ || !trusted_) return;
  held_.error(count_ == 0 ? errors_.wrongCode : errors_.incompleteByte, bytesEnd_, end);
}

void SwoManchester::fail(uint64_t at) {
  const bool report = state_ == State::bits ? trusted_ : isTrusted(3 * (at - begin_));
  state_ = State::idle;
  inStep_ = false;
  if (report) held_.error(errors_.wrongCode, (std::min)(bytesEnd_, at - 1), at);
}

}
