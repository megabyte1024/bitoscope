/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bitoscope::decoders_lowlevel {

struct SampleRange {
  uint64_t least = 0;
  uint64_t most = 0;
  bool holds(uint64_t samples) const { return samples >= least && samples <= most; }
};

template <size_t N>
struct BiPhaseUnits {
  std::array<uint64_t, N> nominal{};
  std::array<SampleRange, N> ranges{};

  size_t count(uint64_t samples) const {
    for (size_t i = 0; i < N; ++i) {
      if (ranges[i].holds(samples)) return i + 1;
    }
    return 0;
  }
};

struct InfraredTiming {
  static constexpr uint64_t kLowestRateHz = 100'000;
  static constexpr uint64_t kLowestCarrierRateHz = 250'000;

  explicit InfraredTiming(uint64_t sampleRateHz);

  uint64_t rateHz;

  SampleRange necLeader;
  SampleRange samsungLeader;
  SampleRange shortLeader;
  SampleRange longLeaderSpace;
  SampleRange repeatSpace;

  SampleRange distancePulse;
  SampleRange distanceZero;
  SampleRange distanceOne;
  uint64_t longestBitSpace;

  SampleRange sircPeriod;
  SampleRange sircSpace;
  SampleRange sircZero;
  SampleRange sircOne;

  SampleRange rc6Period;
  SampleRange rc6LeaderSpace;
  BiPhaseUnits<3> rc6;
  BiPhaseUnits<2> rc5;

  uint64_t shortestPulse;
  uint64_t longestSpaceInFrame;
  uint64_t longestPulseGap;
  uint64_t late;
};

}
