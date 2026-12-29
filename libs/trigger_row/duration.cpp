/*
 * SPDX-License-Identifier: MIT
 */

#include "duration.h"

#include "mul_div.h"

namespace bitoscope::trigger_row {

using fixed_math::mulDivFloor;

uint64_t samplesAtLeast(Duration d, uint64_t rateMilliHz) {
  const uint64_t whole = samplesAtMost(d, rateMilliHz);
  return mulDivFloor(whole, kPicosecondsPerSecondTimesMilli, rateMilliHz) < d.picoseconds ? whole + 1 : whole;
}

uint64_t samplesAtMost(Duration d, uint64_t rateMilliHz) {
  return mulDivFloor(d.picoseconds, rateMilliHz, kPicosecondsPerSecondTimesMilli);
}

uint64_t samplesLessThan(Duration d, uint64_t rateMilliHz) {
  const uint64_t atLeast = samplesAtLeast(d, rateMilliHz);
  return atLeast == 0 ? 0 : atLeast - 1;
}

}
