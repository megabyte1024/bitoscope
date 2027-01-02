/*
 * SPDX-License-Identifier: MIT
 */

#include "infrared_timing.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kNsPerSecond = 1'000'000'000;
constexpr uint64_t kReceiverToleranceNs = 140'000;
constexpr uint64_t kClockToleranceDivisor = 8;
constexpr uint64_t kThreePeriodsOfLowestCarrierNs = 100'000;

constexpr uint64_t kNecUnitNs = 562'500;
constexpr uint64_t kSircUnitNs = 600'000;
constexpr uint64_t kRc5UnitNs = 888'889;
constexpr uint64_t kRc6UnitNs = 444'444;

uint64_t roundedDown(uint64_t ns, uint64_t rateHz) { return ns * rateHz / kNsPerSecond; }
uint64_t roundedUp(uint64_t ns, uint64_t rateHz) { return (ns * rateHz + kNsPerSecond - 1) / kNsPerSecond; }
uint64_t nearest(uint64_t ns, uint64_t rateHz) { return (ns * rateHz + kNsPerSecond / 2) / kNsPerSecond; }

SampleRange around(uint64_t ns, uint64_t rateHz) {
  const uint64_t tolerance = ns / kClockToleranceDivisor + kReceiverToleranceNs;
  return {roundedDown(ns - tolerance, rateHz), roundedUp(ns + tolerance, rateHz)};
}

void meetInTheMiddle(SampleRange& shorter, SampleRange& longer, uint64_t middleNs, uint64_t rateHz) {
  const uint64_t middle = nearest(middleNs, rateHz);
  shorter.most = (std::min)(shorter.most, middle);
  longer.least = (std::max)(longer.least, middle + 1);
}

template <size_t N>
BiPhaseUnits<N> unitsOf(uint64_t unitNs, uint64_t rateHz) {
  BiPhaseUnits<N> units;
  for (size_t i = 0; i < N; ++i) {
    units.nominal[i] = nearest((i + 1) * unitNs, rateHz);
    units.ranges[i] = around((i + 1) * unitNs, rateHz);
    if (i > 0) meetInTheMiddle(units.ranges[i - 1], units.ranges[i], (2 * i + 1) * unitNs / 2, rateHz);
  }
  return units;
}

}

InfraredTiming::InfraredTiming(uint64_t sampleRateHz)
    : rateHz(sampleRateHz),
      necLeader(around(16 * kNecUnitNs, rateHz)),
      samsungLeader(around(8 * kNecUnitNs, rateHz)),
      shortLeader{around(4 * kSircUnitNs, rateHz).least, around(6 * kRc6UnitNs, rateHz).most},
      longLeaderSpace(around(8 * kNecUnitNs, rateHz)),
      repeatSpace(around(4 * kNecUnitNs, rateHz)),
      distancePulse(around(kNecUnitNs, rateHz)),
      distanceZero(around(2 * kNecUnitNs, rateHz)),
      distanceOne(around(4 * kNecUnitNs, rateHz)),
      longestBitSpace(around(3 * kNecUnitNs, rateHz).most),
      sircPeriod(around(5 * kSircUnitNs, rateHz)),
      sircSpace(around(kSircUnitNs, rateHz)),
      sircZero(around(kSircUnitNs, rateHz)),
      sircOne(around(2 * kSircUnitNs, rateHz)),
      rc6Period(around(8 * kRc6UnitNs, rateHz)),
      rc6LeaderSpace(around(2 * kRc6UnitNs, rateHz)),
      rc6(unitsOf<3>(kRc6UnitNs, rateHz)),
      rc5(unitsOf<2>(kRc5UnitNs, rateHz)),
      shortestPulse(rc6.ranges[0].least),
      longestSpaceInFrame(longLeaderSpace.most),
      longestPulseGap(nearest(kThreePeriodsOfLowestCarrierNs, rateHz)),
      late(3 * (sircOne.most + sircSpace.most)) {
  meetInTheMiddle(sircPeriod, rc6Period, (5 * kSircUnitNs + 8 * kRc6UnitNs) / 2, rateHz);
  meetInTheMiddle(rc5.ranges[1], shortLeader, (2 * kRc5UnitNs + 4 * kSircUnitNs) / 2, rateHz);
}

}
