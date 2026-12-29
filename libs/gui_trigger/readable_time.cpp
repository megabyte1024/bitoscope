/*
 * SPDX-License-Identifier: MIT
 */

#include "readable_time.h"

#include <limits>

#include "mul_div.h"

namespace bitoscope::gui_trigger {

namespace {

using trigger_row::Duration;
using trigger_row::kPicosecondsPerSecondTimesMilli;

constexpr uint64_t kLongest = (std::numeric_limits<uint64_t>::max)();
constexpr uint64_t kReadableBelow = 100;

bool isTooLong(uint64_t samples, uint64_t rateMilliHz) {
  return samples >= trigger_row::samplesAtMost(Duration{kLongest}, rateMilliHz);
}

uint64_t wholePicoseconds(uint64_t samples, uint64_t rateMilliHz) {
  return fixed_math::mulDivFloor(samples, kPicosecondsPerSecondTimesMilli, rateMilliHz);
}

uint64_t lastDigitKept(uint64_t picoseconds) {
  uint64_t unit = 1;
  while (picoseconds / unit >= kReadableBelow) unit *= 10;
  return unit;
}

}

Duration readableAtLeast(uint64_t samples, uint64_t rateMilliHz) {
  if (isTooLong(samples, rateMilliHz)) return {kLongest};
  uint64_t time = wholePicoseconds(samples, rateMilliHz);
  if (trigger_row::samplesAtMost({time}, rateMilliHz) < samples) ++time;
  const uint64_t unit = lastDigitKept(time);
  const uint64_t more = (unit - time % unit) % unit;
  return {more > kLongest - time ? kLongest : time + more};
}

Duration readableAtMost(uint64_t samples, uint64_t rateMilliHz) {
  const uint64_t time = isTooLong(samples, rateMilliHz) ? kLongest : wholePicoseconds(samples, rateMilliHz);
  return {time - time % lastDigitKept(time)};
}

}
