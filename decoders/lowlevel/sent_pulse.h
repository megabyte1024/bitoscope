/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>

namespace bitoscope::decoders_lowlevel {

inline constexpr uint64_t kSentCalibrationTicks = 56;
inline constexpr uint64_t kSentLongestPauseTicks = 768 + 768 / 64;

struct SentPulse {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint64_t length() const { return end - begin; }
};

struct SentTiming {
  static constexpr uint64_t kLongestTickNs = 90'000;

  SentTiming(uint64_t sampleRateMilliHz, uint64_t tickNs);
  static uint64_t lowestRateMilliHz(uint64_t tickNs);

  bool mayBeCalibration(uint64_t length) const;

  uint64_t shortestCalibration = 0;
  uint64_t longestCalibration = 0;
};

uint64_t sentTicks(uint64_t length, uint64_t calibration);
bool lastsLongerThanTicks(uint64_t length, uint64_t ticks, uint64_t calibration);
uint8_t sentNibble(uint64_t length, uint64_t calibration);
bool isSentNibble(uint64_t length, uint64_t calibration);
bool isSentPause(uint64_t length, uint64_t calibration);
bool isSameCalibration(uint64_t length, uint64_t calibration);

uint32_t sentCrc(std::span<const uint8_t> nibbles, bool legacy);

}
