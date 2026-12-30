/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace bitoscope::decoders_lowlevel {

struct CanTiming {
  static constexpr uint32_t kFractionBits = 16;

  uint64_t slowBit = 0;
  uint64_t fastBit = 0;
  uint32_t samplePointPercent = 75;

  uint64_t slowBitsInSamples(uint64_t halfBits) const { return (halfBits * slowBit / 2 + kRoundUp) >> kFractionBits; }

  static constexpr uint64_t kRoundUp = (uint64_t{1} << kFractionBits) - 1;
};

struct CanMark {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t row = 0;
  uint32_t cls = 0;
  uint64_t value = 0;
};

struct CanReading {
  std::vector<CanMark> marks;
  bool checksumGood = false;
  uint32_t possibleFastStarts = 1;
  uint64_t needsSamplesUpTo = 0;
  uint64_t frameEnd = 0;
  size_t edgesOfFalseStart = 0;
  std::optional<uint64_t> openFlagBegin;
  uint32_t openFlagClass = 0;
};

struct CanSpan {
  std::span<const uint64_t> edges;
  uint64_t samplesKnown = 0;
  uint64_t previousFrameEnd = 0;
  bool bits = false;
};

CanReading readCanFrame(const CanTiming& timing, const CanSpan& line);

}
