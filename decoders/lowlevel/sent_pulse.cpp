/*
 * SPDX-License-Identifier: MIT
 */

#include "sent_pulse.h"

#include <algorithm>
#include <array>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestTickOfAutoNs = 2'500;
constexpr uint64_t kSamplesPerNominalTick = 5;
constexpr uint64_t kFewestSamplesPerTick = 3;
constexpr uint64_t kMilliHzTimesNs = 1'000'000'000'000;
constexpr uint64_t kShortestNibbleTicks = 12;
constexpr uint64_t kLongestNibbleTicks = 27;

}

uint64_t SentTiming::lowestRateMilliHz(uint64_t tickNs) {
  const uint64_t tick = tickNs == 0 ? kShortestTickOfAutoNs : tickNs;
  return (kSamplesPerNominalTick * kMilliHzTimesNs + tick - 1) / tick;
}

SentTiming::SentTiming(uint64_t sampleRateMilliHz, uint64_t tickNs) {
  const uint64_t samplesPerMs = sampleRateMilliHz / 1'000'000;
  const uint64_t quarterTicks = kSentCalibrationTicks / 4;
  const auto samplesOf = [samplesPerMs](uint64_t ns) { return ns * samplesPerMs / 1'000'000; };
  shortestCalibration = (std::max)(kSentCalibrationTicks * kFewestSamplesPerTick, samplesOf(3 * quarterTicks * tickNs));
  longestCalibration = samplesOf(5 * quarterTicks * (tickNs == 0 ? kLongestTickNs : tickNs)) + 1;
}

bool SentTiming::mayBeCalibration(uint64_t length) const {
  return length >= shortestCalibration && length <= longestCalibration;
}

uint64_t sentTicks(uint64_t length, uint64_t calibration) {
  return (2 * kSentCalibrationTicks * length + calibration) / (2 * calibration);
}

bool lastsLongerThanTicks(uint64_t length, uint64_t ticks, uint64_t calibration) {
  return length * kSentCalibrationTicks > ticks * calibration;
}

uint8_t sentNibble(uint64_t length, uint64_t calibration) {
  return static_cast<uint8_t>(sentTicks(length, calibration) - kShortestNibbleTicks);
}

bool isSentNibble(uint64_t length, uint64_t calibration) {
  const uint64_t ticks = sentTicks(length, calibration);
  return ticks >= kShortestNibbleTicks && ticks <= kLongestNibbleTicks;
}

bool isSentPause(uint64_t length, uint64_t calibration) {
  const uint64_t ticks = sentTicks(length, calibration);
  return ticks >= kShortestNibbleTicks && ticks <= kSentLongestPauseTicks;
}

bool isSameCalibration(uint64_t length, uint64_t calibration) {
  constexpr uint64_t kSamplesLostByMeasuring = 2;
  const uint64_t difference = length > calibration ? length - calibration : calibration - length;
  return difference * 64 <= calibration + kSamplesLostByMeasuring * 64;
}

uint32_t sentCrc(std::span<const uint8_t> nibbles, bool legacy) {
  constexpr std::array<uint8_t, 16> kTable{0, 13, 7, 10, 14, 3, 9, 4, 1, 12, 6, 11, 15, 2, 8, 5};
  uint32_t crc = 5;
  for (const uint8_t nibble : nibbles) crc = kTable[crc] ^ nibble;
  return legacy ? crc : kTable[crc];
}

}
