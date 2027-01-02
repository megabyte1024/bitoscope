/*
 * SPDX-License-Identifier: MIT
 */

#include "dshot_frame.h"

#include <algorithm>

#include "dshot_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kValueBits = 11;
constexpr size_t kTelemetryBit = 11;
constexpr size_t kChecksumBit = 12;
constexpr uint64_t kTenthsOfPercent = 1'000;
constexpr uint64_t kTopThrottle = 1'999;

}

bool DshotFrame::hasOddPulse() {
  for (size_t i = 0; i < count_; ++i) {
    const uint64_t high = pulses_[i].fall - pulses_[i].rise;
    if (high * 8 * (count_ - 1) >= span() && high * (count_ - 1) < span()) continue;
    out_.emit(pulses_[i].rise, pulses_[i].fall, dshot::kRowErrors, dshot::kClassWrongPulse, 0);
    return true;
  }
  return false;
}

bool DshotFrame::isOne(size_t i) const {
  return (pulses_[i].fall - pulses_[i].rise) * 16 * (count_ - 1) > 9 * span();
}

uint64_t DshotFrame::bitEnd(size_t i, uint64_t samples) const {
  uint64_t end = pulses_[i].rise + period();
  if (i + 1 < count_) end = (std::min)(end, pulses_[i + 1].rise);
  return (std::min)((std::max)(end, pulses_[i].fall), samples);
}

void DshotFrame::emitBits(uint64_t samples) {
  for (size_t i = 0; i < count_; ++i) {
    out_.emit(pulses_[i].rise, bitEnd(i, samples), dshot::kRowBits, dshot::kClassBit, isOne(i) ? 1 : 0);
  }
}

void DshotFrame::emitWhole(bool inverted, uint64_t samples) {
  emitBits(samples);
  uint32_t word = 0;
  for (size_t i = 0; i < count_; ++i) word = word << 1 | (isOne(i) ? 1u : 0u);
  const uint32_t twelve = word >> 4;
  const uint32_t value = twelve >> 1;
  const uint32_t sum = twelve ^ (twelve >> 4) ^ (twelve >> 8);
  const uint32_t expected = (inverted ? ~sum : sum) & 0xFu;
  const uint64_t begin = firstRise();
  const uint64_t end = bitEnd(count_ - 1, samples);
  const uint64_t checksumBegin = pulses_[kChecksumBit].rise;

  const bool isThrottle = value >= dshot::kFirstThrottleValue;
  const uint64_t throttle = isThrottle ? value - dshot::kFirstThrottleValue : 0;
  out_.emit(begin, bitEnd(kValueBits - 1, samples), dshot::kRowFields,
            isThrottle ? dshot::kClassThrottleShare : dshot::kClassValue,
            isThrottle ? (throttle * kTenthsOfPercent + kTopThrottle / 2) / kTopThrottle : value);
  out_.emit(pulses_[kTelemetryBit].rise, bitEnd(kTelemetryBit, samples), dshot::kRowFields, dshot::kClassTelemetry,
            twelve & 1u);
  out_.emit(checksumBegin, end, dshot::kRowFields, dshot::kClassChecksum, word & 0xFu);

  if ((word & 0xFu) != expected) {
    out_.emit(checksumBegin, end, dshot::kRowErrors, dshot::kClassWrongChecksum, expected);
  } else if (isThrottle) {
    out_.emit(begin, end, dshot::kRowFrames, dshot::kClassThrottle, throttle);
  } else {
    out_.emit(begin, end, dshot::kRowFrames, dshot::commandClass(value), value);
  }
}

}
