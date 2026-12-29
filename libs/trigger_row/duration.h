/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <compare>
#include <cstdint>

namespace bitoscope::trigger_row {

struct Duration {
  uint64_t picoseconds = 0;
  auto operator<=>(const Duration&) const = default;
};

inline constexpr uint64_t kPicosecondsPerSecondTimesMilli = 1'000'000'000'000'000;

uint64_t samplesAtLeast(Duration d, uint64_t rateMilliHz);

uint64_t samplesAtMost(Duration d, uint64_t rateMilliHz);

uint64_t samplesLessThan(Duration d, uint64_t rateMilliHz);

}
