/*
 * SPDX-License-Identifier: MIT
 */

#include "ws2812_line.h"

#include "ws2812_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kNanosecondsMilliHz = 1'000'000'000'000;

uint64_t samplesBelow(uint64_t rateMilliHz, uint64_t nanoseconds) {
  return rateMilliHz * nanoseconds / kNanosecondsMilliHz;
}

uint64_t samplesAbove(uint64_t rateMilliHz, uint64_t nanoseconds) {
  return (rateMilliHz * nanoseconds + kNanosecondsMilliHz - 1) / kNanosecondsMilliHz;
}

}

Ws2812Times::Ws2812Times(uint64_t rateMilliHz)
    : lengths{.oneFast = samplesBelow(rateMilliHz, 500),
              .oneSlow = samplesBelow(rateMilliHz, 850),
              .slowPeriod = samplesBelow(rateMilliHz, 2'000),
              .bitFast = samplesBelow(rateMilliHz, 1'200),
              .bitSlow = samplesBelow(rateMilliHz, 2'200)},
      shortestPulse(samplesBelow(rateMilliHz, 150)),
      longestHigh(samplesAbove(rateMilliHz, 1'700)),
      reset(samplesAbove(rateMilliHz, 50'000)),
      lateness(Ws2812Frame::kMostBits * (reset + longestHigh)) {}

void Ws2812Line::edge(uint64_t at, bool isHigh) {
  advance(at);
  isHigh_ = isHigh;
  if (isHigh) {
    rise(at);
  } else {
    fall(at);
  }
}

void Ws2812Line::advance(uint64_t position) {
  if (isHigh_) {
    if (isArmed_ && position - rise_ > times_.longestHigh) wrongPulse(rise_, rise_ + times_.longestHigh + 1);
    return;
  }
  if (!isArmed_) {
    isArmed_ = position - fall_ >= times_.reset;
    return;
  }
  if (frame_.hasWholeLed() && position >= frame_.wholeLedEndsBy()) frame_.endLed(Ws2812Frame::kNotKnown, position);
  if (frame_.isOpen() && position - fall_ >= times_.reset) frame_.latch(fall_, times_.reset);
}

void Ws2812Line::rise(uint64_t at) {
  if (!isArmed_) return;
  if (frame_.isOpen() && at - fall_ < times_.shortestPulse) {
    wrongPulse(fall_, at);
    return;
  }
  if (frame_.hasWholeLed()) frame_.endLed(at, at);
  rise_ = at;
}

void Ws2812Line::fall(uint64_t at) {
  fall_ = at;
  if (!isArmed_) return;
  if (at - rise_ < times_.shortestPulse) {
    wrongPulse(rise_, at);
    return;
  }
  frame_.add({rise_, at});
}

void Ws2812Line::wrongPulse(uint64_t begin, uint64_t end) {
  frame_.discard(end);
  out_.emit(begin, end, ws2812::kRowErrors, ws2812::kClassWrongPulse, 0);
  isArmed_ = false;
}

uint64_t Ws2812Line::oldestOpenAt(uint64_t position) {
  advance(position);
  if (!isArmed_) return position;
  return frame_.oldestOpen(isHigh_ ? rise_ : position);
}

void Ws2812Line::finish(uint64_t samples) {
  advance(samples);
  const bool isPulseOpen = isHigh_ && isArmed_;
  if (isPulseOpen || frame_.isOpen()) {
    if (frame_.hasWholeLed()) frame_.endLed(Ws2812Frame::kNotKnown, samples);
    frame_.cut(isPulseOpen ? rise_ : samples, samples);
  }
}

}
