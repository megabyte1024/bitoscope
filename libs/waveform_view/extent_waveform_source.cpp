/*
 * SPDX-License-Identifier: MIT
 */

#include "extent_waveform_source.h"

#include <algorithm>
#include <format>

namespace bitoscope::waveform_view {

ExtentWaveformSource::ExtentWaveformSource(const WaveformSource& inner, uint64_t first, uint64_t count)
    : inner_(inner), first_(first), count_(count) {}

void ExtentWaveformSource::setExtent(uint64_t first, uint64_t count) {
  first_ = first;
  count_ = count;
}

uint32_t ExtentWaveformSource::channelCount() const { return inner_.channelCount(); }

uint64_t ExtentWaveformSource::sampleCount() const {
  const uint64_t held = inner_.sampleCount();
  if (held <= first_) return 0;
  return (std::min)(count_, held - first_);
}

uint64_t ExtentWaveformSource::sampleRateMilliHz() const { return inner_.sampleRateMilliHz(); }

std::expected<void, std::string> ExtentWaveformSource::summary(uint32_t channel, uint64_t begin, uint64_t end,
                                                               std::span<ColumnSummary> out) const {
  if (begin >= end || end > sampleCount()) {
    return std::unexpected(std::format("range [{}, {}) is not inside capture's {} samples", begin, end, sampleCount()));
  }
  return inner_.summary(channel, first_ + begin, first_ + end, out);
}

uint64_t ExtentWaveformSource::summaryBlockSamples() const { return inner_.summaryBlockSamples(); }

uint64_t ExtentWaveformSource::summaryBlockPhase() const {
  const uint64_t block = inner_.summaryBlockSamples();
  if (block == 0) return 0;
  return (inner_.summaryBlockPhase() + first_) % block;
}

uint64_t ExtentWaveformSource::summaryPendingBefore() const {
  const uint64_t inner = inner_.summaryPendingBefore();
  return inner > first_ ? inner - first_ : 0;
}

SeenLevels ExtentWaveformSource::blockRange(uint32_t channel, uint64_t begin, uint64_t end) const {
  if (begin >= end || end > sampleCount()) return SeenLevels::Unknown;
  return inner_.blockRange(channel, first_ + begin, first_ + end);
}

bool ExtentWaveformSource::level(uint32_t channel, uint64_t sample) const {
  return inner_.level(channel, first_ + sample);
}

std::optional<uint64_t> ExtentWaveformSource::nextEdgeBefore(uint32_t channel, uint64_t from,
                                                             uint64_t limit) const {
  const std::optional<uint64_t> edge =
    inner_.nextEdgeBefore(channel, first_ + from, first_ + (std::min)(limit, sampleCount()));
  if (!edge) return std::nullopt;
  return *edge - first_;
}

std::optional<uint64_t> ExtentWaveformSource::previousEdgeAfter(uint32_t channel, uint64_t from,
                                                                uint64_t floor) const {
  if (sampleCount() == 0) return std::nullopt;
  const uint64_t last = (std::min)(from, sampleCount() - 1);
  const std::optional<uint64_t> edge = inner_.previousEdgeAfter(channel, first_ + last, first_ + floor);
  if (!edge) return std::nullopt;
  return *edge - first_;
}

EmptyWaveformSource::EmptyWaveformSource(uint32_t channels, uint64_t sampleRateMilliHz)
    : channels_(channels), rate_(sampleRateMilliHz) {}

std::expected<void, std::string> EmptyWaveformSource::summary(uint32_t, uint64_t, uint64_t,
                                                              std::span<ColumnSummary>) const {
  return std::unexpected(std::string("there are no samples"));
}

}
