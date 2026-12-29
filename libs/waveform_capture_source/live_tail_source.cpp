/*
 * SPDX-License-Identifier: MIT
 */

#include "live_tail_source.h"

#include <algorithm>
#include <bit>
#include <format>

namespace bitoscope::waveform_capture_source {

namespace wv = bitoscope::waveform_view;

namespace {

constexpr uint64_t kWordSamples = 64;

}

LiveTailWaveformSource::LiveTailWaveformSource(const wv::WaveformSource& stored, const capture::CaptureTail& tail)
    : stored_(stored), tail_(tail) {}

uint32_t LiveTailWaveformSource::channelCount() const { return stored_.channelCount(); }

uint64_t LiveTailWaveformSource::sampleCount() const {
  return tail_.count == 0 ? stored_.sampleCount() : tailEnd();
}

uint64_t LiveTailWaveformSource::sampleRateMilliHz() const { return stored_.sampleRateMilliHz(); }

std::expected<void, std::string> LiveTailWaveformSource::summary(uint32_t channel, uint64_t begin, uint64_t end,
                                                                 std::span<wv::ColumnSummary> out) const {
  if (!reachesTail(end)) return stored_.summary(channel, begin, end, out);
  if (channel >= channelCount()) return std::unexpected(std::format("channel {} does not exist", channel));
  const uint64_t block = summaryBlockSamples();
  if (block == 0) return std::unexpected(std::string("this capture builds no pyramid"));
  if (out.empty()) return std::unexpected(std::string("summary needs at least one column"));
  if (begin >= end) {
    return std::unexpected(std::format("range [{}, {}) is empty", begin, end));
  }
  if (end > tailEnd()) {
    return std::unexpected(std::format("range ends at {} but only {} samples have been captured", end, tailEnd()));
  }
  const uint64_t range = end - begin;
  const uint64_t columns = out.size();
  if (range / columns < block) {
    return std::unexpected(std::format("columns of {} samples are narrower than pyramid's base bucket: read segments "
                                       "directly", range / columns));
  }
  for (uint64_t j = 0; j < columns; ++j) {
    const uint64_t s = begin + range / columns * j + range % columns * j / columns;
    const uint64_t e = begin + range / columns * (j + 1) + range % columns * (j + 1) / columns;
    out[static_cast<size_t>(j)] = exactRange(channel, s, e);
  }
  return {};
}

uint64_t LiveTailWaveformSource::summaryBlockSamples() const { return stored_.summaryBlockSamples(); }

uint64_t LiveTailWaveformSource::summaryBlockPhase() const { return stored_.summaryBlockPhase(); }

uint64_t LiveTailWaveformSource::summaryPendingBefore() const { return stored_.summaryPendingBefore(); }

wv::SeenLevels LiveTailWaveformSource::blockRange(uint32_t channel, uint64_t begin, uint64_t end) const {
  if (!reachesTail(end)) return stored_.blockRange(channel, begin, end);
  const uint64_t block = summaryBlockSamples();
  if (channel >= channelCount() || block == 0 || begin >= end || end > tailEnd()) return wv::SeenLevels::Unknown;
  if (begin % block != 0 || end % block != 0) return wv::SeenLevels::Unknown;
  const wv::ColumnSummary seen = exactRange(channel, begin, end);
  if (seen.has_zero && seen.has_one) return wv::SeenLevels::Both;
  return seen.has_one ? wv::SeenLevels::One : wv::SeenLevels::Zero;
}

bool LiveTailWaveformSource::level(uint32_t channel, uint64_t sample) const {
  if (!reachesTail(sample + 1)) return stored_.level(channel, sample);
  return tail_.level(channel, sample);
}

std::optional<uint64_t> LiveTailWaveformSource::nextEdgeBefore(uint32_t channel, uint64_t from,
                                                               uint64_t limit) const {
  if (tail_.count == 0) return stored_.nextEdgeBefore(channel, from, limit);
  if (from >= tail_.first_sample) return nextInTail(channel, tail_.level(channel, from), from + 1, limit);
  if (const auto edge = stored_.nextEdgeBefore(channel, from, (std::min)(limit, tail_.first_sample))) return edge;
  if (limit <= tail_.first_sample) return std::nullopt;
  return nextInTail(channel, stored_.level(channel, from), tail_.first_sample, limit);
}

std::optional<uint64_t> LiveTailWaveformSource::previousEdgeAfter(uint32_t channel, uint64_t from,
                                                                  uint64_t floor) const {
  if (tail_.count == 0) return stored_.previousEdgeAfter(channel, from, floor);
  from = (std::min)(from, tailEnd() - 1);
  if (from < tail_.first_sample) return stored_.previousEdgeAfter(channel, from, floor);
  const bool current = tail_.level(channel, from);
  if (const auto other = lastInTail(channel, current, from)) {
    return *other + 1 > floor ? std::optional(*other + 1) : std::nullopt;
  }
  if (tail_.first_sample <= floor) return std::nullopt;
  if (stored_.level(channel, tail_.first_sample - 1) != current) return tail_.first_sample;
  return stored_.previousEdgeAfter(channel, tail_.first_sample - 1, floor);
}

bool LiveTailWaveformSource::reachesTail(uint64_t end) const { return tail_.count != 0 && end > tail_.first_sample; }

uint64_t LiveTailWaveformSource::tailEnd() const { return tail_.first_sample + tail_.count; }

std::optional<uint64_t> LiveTailWaveformSource::nextInTail(uint32_t channel, bool level, uint64_t begin,
                                                           uint64_t limit) const {
  if (limit <= begin) return std::nullopt;
  const uint64_t stop = (std::min)(limit, tailEnd()) - tail_.first_sample;
  const uint64_t at = begin - tail_.first_sample;
  const uint64_t flip = level ? ~uint64_t{0} : 0;
  for (uint64_t w = at / kWordSamples; w * kWordSamples < stop; ++w) {
    uint64_t other = tail_.word(channel, w) ^ flip;
    if (w == at / kWordSamples) other &= ~uint64_t{0} << (at % kWordSamples);
    if (other == 0) continue;
    const uint64_t found = w * kWordSamples + static_cast<uint64_t>(std::countr_zero(other));
    if (found >= stop) return std::nullopt;
    return tail_.first_sample + found;
  }
  return std::nullopt;
}

std::optional<uint64_t> LiveTailWaveformSource::lastInTail(uint32_t channel, bool level, uint64_t end) const {
  const uint64_t stop = end - tail_.first_sample;
  const uint64_t flip = level ? ~uint64_t{0} : 0;
  for (uint64_t w = (stop + kWordSamples - 1) / kWordSamples; w-- > 0;) {
    uint64_t other = tail_.word(channel, w) ^ flip;
    const uint64_t bits = stop - w * kWordSamples;
    if (bits < kWordSamples) other &= (uint64_t{1} << bits) - 1;
    if (other == 0) continue;
    return tail_.first_sample + w * kWordSamples + (kWordSamples - 1 - static_cast<uint64_t>(std::countl_zero(other)));
  }
  return std::nullopt;
}

wv::ColumnSummary LiveTailWaveformSource::exactRange(uint32_t channel, uint64_t begin, uint64_t end) const {
  const bool first = level(channel, begin);
  if (nextEdgeBefore(channel, begin, end)) return wv::ColumnSummary{true, true};
  return wv::ColumnSummary{!first, first};
}

}
