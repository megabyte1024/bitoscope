/*
 * SPDX-License-Identifier: MIT
 */

#include "fixed_time.h"

#include "mul_div.h"

namespace bitoscope::waveform_view {

using fixed_math::mulDivFloor;
using fixed_math::mulDivRound;

namespace {

constexpr uint64_t kPsPerSecondTimesMilli = 1'000'000'000'000'000ULL;

}

int64_t sampleTimePicoseconds(int64_t sample, uint64_t sampleRateMilliHz) {
  if (sample >= 0) {
    return static_cast<int64_t>(mulDivFloor(static_cast<uint64_t>(sample), kPsPerSecondTimesMilli, sampleRateMilliHz));
  }
  return -static_cast<int64_t>(
      mulDivFloor(static_cast<uint64_t>(-sample), kPsPerSecondTimesMilli, sampleRateMilliHz));
}

int64_t samplesFromPicoseconds(int64_t picoseconds, uint64_t sampleRateMilliHz) {
  if (picoseconds >= 0) {
    return static_cast<int64_t>(mulDivFloor(static_cast<uint64_t>(picoseconds), sampleRateMilliHz, kPsPerSecondTimesMilli));
  }
  return -static_cast<int64_t>(
      mulDivFloor(static_cast<uint64_t>(-picoseconds), sampleRateMilliHz, kPsPerSecondTimesMilli));
}

uint64_t frequencyMilliHzFromPeriod(int64_t periodPicoseconds) {
  return mulDivRound(1, kPsPerSecondTimesMilli, static_cast<uint64_t>(periodPicoseconds));
}

uint32_t dutyBasisPoints(int64_t highPicoseconds, int64_t periodPicoseconds) {
  return static_cast<uint32_t>(
      mulDivRound(static_cast<uint64_t>(highPicoseconds), 10000, static_cast<uint64_t>(periodPicoseconds)));
}

}
