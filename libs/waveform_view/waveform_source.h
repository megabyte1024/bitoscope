/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>

namespace bitoscope::waveform_view {

struct ColumnSummary {
  bool has_zero = false;
  bool has_one = false;
};

enum class SeenLevels : uint8_t { Unknown = 0, One = 1, Zero = 2, Both = 3 };

constexpr SeenLevels operator|(SeenLevels a, SeenLevels b) {
  return static_cast<SeenLevels>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

constexpr bool isSeen(bool level, SeenLevels in) {
  const SeenLevels wanted = level ? SeenLevels::One : SeenLevels::Zero;
  return (in | wanted) == in;
}

class WaveformSource {
 public:
  virtual ~WaveformSource() = default;

  virtual uint32_t channelCount() const = 0;

  virtual uint64_t sampleCount() const = 0;

  virtual uint64_t sampleRateMilliHz() const = 0;

  virtual std::expected<void, std::string> summary(uint32_t channel, uint64_t begin, uint64_t end,
                                                     std::span<ColumnSummary> out) const = 0;

  virtual uint64_t summaryBlockSamples() const { return 0; }

  virtual uint64_t summaryBlockPhase() const { return 0; }

  virtual uint64_t summaryPendingBefore() const { return 0; }

  virtual SeenLevels blockRange([[maybe_unused]] uint32_t channel, [[maybe_unused]] uint64_t begin,
                                [[maybe_unused]] uint64_t end) const {
    return SeenLevels::Unknown;
  }

  virtual bool level(uint32_t channel, uint64_t sample) const = 0;

  virtual std::optional<uint64_t> nextEdgeBefore(uint32_t channel, uint64_t from, uint64_t limit) const = 0;

  virtual std::optional<uint64_t> previousEdgeAfter(uint32_t channel, uint64_t from, uint64_t floor) const = 0;

  std::optional<uint64_t> nextEdge(uint32_t channel, uint64_t from) const {
    return nextEdgeBefore(channel, from, sampleCount());
  }

  std::optional<uint64_t> previousEdge(uint32_t channel, uint64_t from) const {
    return previousEdgeAfter(channel, from, 0);
  }
};

}
