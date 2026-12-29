/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_waveform_source.h"

#include <algorithm>
#include <bit>
#include <format>

#include "pyramid.h"

namespace bitoscope::waveform_capture_source {

namespace {

constexpr uint64_t kBucket = capture::Pyramid::kBaseBucketSamples;
constexpr uint64_t kFanout = capture::Pyramid::kFanout;

uint64_t roundUp(uint64_t value, uint64_t step) { return (value + step - 1) / step * step; }

}

uint64_t windowCacheSlots(uint64_t cacheBytesPerChannel, uint64_t windowBytes, uint64_t planWindows) {
  const uint64_t fit = windowBytes == 0 ? planWindows : cacheBytesPerChannel / windowBytes;
  return (std::min)((std::max)(kMinCachedWindows, fit), planWindows);
}

CaptureWaveformSource::CaptureWaveformSource(const capture::RawCaptureBuffer& buffer, uint64_t cacheBytesPerChannel)
    : buffer_(buffer),
      chunkSamples_((std::max)(uint64_t{8}, uint64_t{buffer.plan().samplesPackedTogether()})),
      slotsPerChannel_(windowCacheSlots(cacheBytesPerChannel, chunkSamples_ / 8,
                                        (buffer.plan().totalSamples() + chunkSamples_ - 1) / chunkSamples_)),
      states_(buffer.plan().channels()) {
  for (ChannelState& state : states_) state.slots.resize(static_cast<size_t>(slotsPerChannel_));
}

uint64_t CaptureWaveformSource::chunksDecoded() const {
  uint64_t total = 0;
  for (const ChannelState& state : states_) total += state.chunksDecoded;
  return total;
}

uint64_t CaptureWaveformSource::chunksDecodedOn(uint32_t channel) const {
  return channel < states_.size() ? states_[channel].chunksDecoded : 0;
}

uint64_t CaptureWaveformSource::cachedWindowBytes() const {
  uint64_t total = 0;
  for (const ChannelState& state : states_) {
    for (const Chunk& slot : state.slots) total += slot.filled ? slot.bytes.size() : 0;
  }
  return total;
}

std::optional<std::string> CaptureWaveformSource::lastReadError() const {
  for (const ChannelState& state : states_) {
    if (state.lastReadError.has_value()) return state.lastReadError;
  }
  return std::nullopt;
}

uint32_t CaptureWaveformSource::channelCount() const { return buffer_.plan().channels(); }

uint64_t CaptureWaveformSource::sampleCount() const { return buffer_.readableSampleCount(); }

uint64_t CaptureWaveformSource::sampleRateMilliHz() const { return buffer_.plan().sampleRateMilliHz(); }

std::expected<void, std::string> CaptureWaveformSource::summary(uint32_t channel, uint64_t begin, uint64_t end,
                                                                std::span<waveform_view::ColumnSummary> out) const {
  if (channel >= channelCount()) {
    return std::unexpected(std::format("channel {} does not exist", channel));
  }
  std::vector<capture::Bucket>& scratch = stateOf(channel).scratch;
  scratch.assign(out.size(), capture::Bucket{});
  if (auto summarized = buffer_.pyramidSummary(channel, begin, end, scratch); !summarized) {
    return std::unexpected(summarized.error());
  }
  for (size_t j = 0; j < out.size(); ++j) {
    out[j] = waveform_view::ColumnSummary{scratch[j].has_zero, scratch[j].has_one};
  }
  return {};
}

uint64_t CaptureWaveformSource::summaryBlockSamples() const { return buffer_.hasPyramid() ? kBucket : 0; }

uint64_t CaptureWaveformSource::summaryPendingBefore() const { return buffer_.summaryPendingBefore(); }

waveform_view::SeenLevels CaptureWaveformSource::blockRange(uint32_t channel, uint64_t begin, uint64_t end) const {
  using waveform_view::SeenLevels;
  static_assert(static_cast<uint8_t>(SeenLevels::One) == capture::kBucketHasOne);
  static_assert(static_cast<uint8_t>(SeenLevels::Zero) == capture::kBucketHasZero);
  if (channel >= channelCount()) return SeenLevels::Unknown;
  return static_cast<SeenLevels>(buffer_.pyramidRangeExact(channel, begin, end));
}

const CaptureWaveformSource::Chunk* CaptureWaveformSource::chunkFor(uint32_t channel, uint64_t sample) const {
  if (channel >= states_.size()) return nullptr;
  ChannelState& state = stateOf(channel);
  if (sample - state.lastFirst < state.lastSamples) return state.last;
  const uint64_t total = sampleCount();
  if (sample >= total) return nullptr;
  const uint64_t index = sample / chunkSamples_;
  const uint64_t first = index * chunkSamples_;
  const uint64_t samples = (std::min)(chunkSamples_, total - first);
  Chunk& slot = state.slots[static_cast<size_t>(index % slotsPerChannel_)];
  const auto remember = [&] {
    state.last = &slot;
    state.lastFirst = first;
    state.lastSamples = samples;
    return &slot;
  };
  if (slot.filled && slot.index == index && slot.samples == samples) return remember();
  state.lastSamples = 0;
  const bool grown = slot.filled && slot.index == index && slot.samples < samples && slot.samples % 8 == 0;
  const size_t have = grown ? slot.bytes.size() : 0;
  slot.filled = false;
  slot.bytes.resize(static_cast<size_t>((samples + 7) / 8));
  std::expected<bool, std::string> whole = false;
  if (have == 0) whole = buffer_.readWholeWindow(channel, first, slot.bytes);
  if (whole.has_value() && !*whole) {
    whole = buffer_.read(channel, first / 8 + have, std::span<uint8_t>(slot.bytes).subspan(have))
              .transform([] { return true; });
  }
  if (!whole) {
    state.lastReadError = std::move(whole.error());
    return nullptr;
  }
  ++state.chunksDecoded;
  slot.index = index;
  slot.samples = samples;
  slot.filled = true;
  return remember();
}

bool CaptureWaveformSource::level(uint32_t channel, uint64_t sample) const {
  const Chunk* chunk = chunkFor(channel, sample);
  if (chunk == nullptr) return false;
  const uint64_t at = sample - chunk->index * chunkSamples_;
  return ((chunk->bytes[static_cast<size_t>(at / 8)] >> (at % 8)) & 1u) != 0;
}

std::optional<uint64_t> CaptureWaveformSource::scanForward(uint32_t channel, bool level, uint64_t begin,
                                                           uint64_t end) const {
  const uint8_t flat = level ? 0xFF : 0x00;
  uint64_t s = begin;
  while (s < end) {
    const Chunk* chunk = chunkFor(channel, s);
    if (chunk == nullptr) return std::nullopt;
    const uint64_t first = chunk->index * chunkSamples_;
    const uint64_t stop = (std::min)(end, first + chunk->samples);
    while (s < stop) {
      const uint64_t at = s - first;
      const uint8_t byte = chunk->bytes[static_cast<size_t>(at / 8)];
      if (at % 8 == 0 && s + 8 <= stop) {
        if (byte != flat) {
          return s + static_cast<uint64_t>(std::countr_zero(static_cast<unsigned>(byte ^ flat)));
        }
        s += 8;
        continue;
      }
      if ((((byte >> (at % 8)) & 1u) != 0) != level) return s;
      ++s;
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> CaptureWaveformSource::scanBackward(uint32_t channel, bool level, uint64_t begin,
                                                            uint64_t end) const {
  const uint8_t flat = level ? 0xFF : 0x00;
  uint64_t s = end;
  while (s > begin) {
    const Chunk* chunk = chunkFor(channel, s - 1);
    if (chunk == nullptr) return std::nullopt;
    const uint64_t first = chunk->index * chunkSamples_;
    const uint64_t stop = (std::max)(begin, first);
    while (s > stop) {
      const uint64_t at = s - 1 - first;
      const uint8_t byte = chunk->bytes[static_cast<size_t>(at / 8)];
      if (at % 8 == 7 && s - 8 >= stop) {
        if (byte != flat) {
          return s - 1 - static_cast<uint64_t>(std::countl_zero(static_cast<uint8_t>(byte ^ flat)));
        }
        s -= 8;
        continue;
      }
      if ((((byte >> (at % 8)) & 1u) != 0) != level) return s - 1;
      --s;
    }
  }
  return std::nullopt;
}

std::optional<bool> CaptureWaveformSource::rangeHasOther(uint32_t channel, bool level, uint64_t begin,
                                                         uint64_t end) const {
  std::vector<capture::Bucket>& scratch = stateOf(channel).scratch;
  scratch.assign(1, capture::Bucket{});
  if (!buffer_.pyramidSummary(channel, begin, end, scratch)) return std::nullopt;
  return level ? scratch[0].has_zero : scratch[0].has_one;
}

std::optional<uint64_t> CaptureWaveformSource::searchForward(uint32_t channel, bool level, uint64_t begin,
                                                             uint64_t end) const {
  uint64_t s = begin;
  const uint64_t unsummarizedTo = (std::min)((std::max)(roundUp(s, kBucket), roundUp(summaryPendingBefore(), kBucket)),
                                             end);
  if (auto found = scanForward(channel, level, s, unsummarizedTo)) return found;
  s = (std::max)(s, unsummarizedTo);

  while (s < end) {
    uint64_t span = kBucket;
    while (s % (span * kFanout) == 0 && s + span * kFanout <= end) span *= kFanout;
    for (;;) {
      const uint64_t to = (std::min)(s + span, end);
      if (to - s < kBucket) return scanForward(channel, level, s, end);
      const std::optional<bool> other = rangeHasOther(channel, level, s, to);
      if (!other.has_value()) return scanForward(channel, level, s, end);
      if (!*other) {
        s = to;
        break;
      }
      if (span == kBucket) return scanForward(channel, level, s, to);
      span /= kFanout;
    }
  }
  return std::nullopt;
}

std::optional<uint64_t> CaptureWaveformSource::searchBackward(uint32_t channel, bool level, uint64_t begin,
                                                              uint64_t end) const {
  uint64_t s = (std::max)(end - end % kBucket, begin);
  if (auto found = scanBackward(channel, level, s, end)) return found;

  const uint64_t summarizedFrom = roundUp((std::max)(begin, summaryPendingBefore()), kBucket);
  while (s > summarizedFrom) {
    uint64_t span = kBucket;
    while (s % (span * kFanout) == 0 && s - summarizedFrom >= span * kFanout) span *= kFanout;
    for (;;) {
      const uint64_t from = s - span;
      const std::optional<bool> other = rangeHasOther(channel, level, from, s);
      if (!other.has_value()) return scanBackward(channel, level, begin, s);
      if (!*other) {
        s = from;
        break;
      }
      if (span == kBucket) return scanBackward(channel, level, from, s);
      span /= kFanout;
    }
  }
  return scanBackward(channel, level, begin, s);
}

std::optional<uint64_t> CaptureWaveformSource::nextEdgeBefore(uint32_t channel, uint64_t from, uint64_t limit) const {
  limit = (std::min)(limit, sampleCount());
  if (channel >= channelCount() || from >= limit || from + 1 >= limit) return std::nullopt;
  Memo& memo = stateOf(channel).nextMemo;
  const bool known = memo.valid && memo.from <= from && from < memo.searchedTo;
  if (!known) memo = Memo{true, from, from + 1, std::nullopt};
  if (!memo.edge.has_value() && memo.searchedTo < limit) {
    memo.edge = searchForward(channel, level(channel, from), memo.searchedTo, limit);
    memo.searchedTo = memo.edge.value_or(limit);
  }
  return memo.edge.has_value() && *memo.edge < limit ? memo.edge : std::nullopt;
}

std::optional<uint64_t> CaptureWaveformSource::previousEdgeAfter(uint32_t channel, uint64_t from,
                                                                 uint64_t floor) const {
  const uint64_t total = sampleCount();
  if (channel >= channelCount() || total == 0) return std::nullopt;
  from = (std::min)(from, total - 1);
  if (from <= floor) return std::nullopt;
  Memo& memo = stateOf(channel).previousMemo;
  const bool known = memo.valid && from <= memo.from && from >= memo.searchedTo;
  if (!known) memo = Memo{true, from, from, std::nullopt};
  if (!memo.edge.has_value() && memo.searchedTo > floor) {
    const std::optional<uint64_t> other = searchBackward(channel, level(channel, from), floor, memo.searchedTo);
    if (other.has_value()) memo.edge = *other + 1;
    memo.searchedTo = memo.edge.value_or(floor);
  }
  return memo.edge.has_value() && *memo.edge > floor ? memo.edge : std::nullopt;
}

}
