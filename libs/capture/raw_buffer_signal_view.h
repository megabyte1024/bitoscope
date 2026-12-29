/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "capture_extent.h"
#include "decoder.h"
#include "raw_capture_buffer.h"

namespace bitoscope::capture {

class RawBufferSignalView final : public decode::SignalView {
 public:
  using BeforeAllocate = std::function<void(uint64_t bytes)>;

  static std::expected<RawBufferSignalView, std::string> create(
      const RawCaptureBuffer& buffer, CaptureExtent extent, ExtentTail tail = ExtentTail::Exact,
      BeforeAllocate before_allocate = {}) {
    if (!buffer.finalized()) return std::unexpected("capture buffer is not finalized");
    if (buffer.windowCount() == 0) return std::unexpected("capture holds no samples");

    if (extent.count == 0) {
      return std::unexpected(
          "capture's extent was not set: CaptureExtent defaults to {0, 0}, and view "
          "must be told which samples it holds");
    }
    if (extent.first_sample > (std::numeric_limits<uint64_t>::max)() - extent.count) {
      return std::unexpected(std::format(
          "capture's extent overflows: first_sample {} + count {} does not fit in 64 bits",
          extent.first_sample, extent.count));
    }
    const uint64_t extent_end = extent.first_sample + extent.count;
    const auto records = buffer.indexRange(0, buffer.sampleCount());
    const bool runs_past_inside_last_window = tail == ExtentTail::InsideLastWindow &&
                                              buffer.sampleCount() > extent_end &&
                                              !records.empty() &&
                                              records.back().first_sample_index < extent_end;
    const bool runs_past_trimmed = tail == ExtentTail::Trimmed && buffer.sampleCount() > extent_end;
    if (buffer.sampleCount() != extent_end && !runs_past_inside_last_window && !runs_past_trimmed) {
      return std::unexpected(std::format(
          "buffer holds {} samples, but capture's extent is [{}, {})",
          buffer.sampleCount(), extent.first_sample, extent_end));
    }

    for (size_t i = 0; i + 1 < records.size(); ++i) {
      const IndexRecord& r = records[i];
      if (r.num_samples % 8 != 0) {
        return std::unexpected(std::format(
            "window at sample {} holds {} samples, not whole number of bytes, and another follows",
            r.first_sample_index, r.num_samples));
      }
    }

    RawBufferSignalView view;
    view.buffer_ = &buffer;
    view.extent_ = extent;
    view.tail_ = tail;
    try {
      if (before_allocate) before_allocate(uint64_t{buffer.plan().channels()} * sizeof(Cached));
      view.cache_.assign(buffer.plan().channels(), Cached{});
      const uint64_t block_bytes = (uint64_t{buffer.plan().samplesPackedTogether()} + 7) / 8;
      for (Cached& c : view.cache_) {
        if (before_allocate) before_allocate(block_bytes);
        c.bytes.resize(static_cast<size_t>(block_bytes));
      }
    } catch (const std::bad_alloc&) {
      return std::unexpected(
          "out of memory for signal view's per-channel decode blocks");
    }
    return view;
  }

  const RawCaptureBuffer& buffer() const { return *buffer_; }
  CaptureExtent extent() const { return extent_; }
  ExtentTail tail() const { return tail_; }

  uint32_t channelCount() const override { return buffer_->plan().channels(); }
  uint64_t sampleCount() const override { return extent_.count; }
  uint64_t sampleRateMilliHz() const override { return buffer_->plan().sampleRateMilliHz(); }

  bool level(uint32_t channel, uint64_t index) const override {
    if (failed() || channel >= channelCount() || index >= sampleCount()) return false;
    const uint64_t a = extent_.first_sample + index;
    const std::optional<uint8_t> byte = byteAt(channel, a / 8);
    return byte.has_value() && ((*byte >> (a % 8)) & 1u) != 0;
  }

  std::string readError() const override { return read_error_; }

  std::optional<uint64_t> nextEdgeBefore(uint32_t channel, uint64_t from, decode::EdgeKind edge,
                                         uint64_t limit) const override {
    const uint64_t searched = (std::min)(limit, sampleCount());
    if (failed() || channel >= channelCount() || from >= searched || from + 1 >= searched) {
      return std::nullopt;
    }
    const uint64_t end = extent_.first_sample + searched;
    bool before = level(channel, from);
    if (failed()) return std::nullopt;
    for (uint64_t at = extent_.first_sample + from + 1; at < end;) {
      if (!ensureCached(channel, at / 8)) return std::nullopt;
      const Cached& window = cache_[channel];
      const uint64_t first = window.first_byte * 8;
      const uint64_t stop = (std::min)(end - first, window.byte_count * 8);
      if (const auto found = edgeWithin(window.bytes.data(), at - first, stop, before, edge)) {
        return first + *found - extent_.first_sample;
      }
      before = ((window.bytes[static_cast<size_t>((stop - 1) / 8)] >> ((stop - 1) % 8)) & 1u) != 0;
      at = first + stop;
    }
    return std::nullopt;
  }

 private:
  static constexpr uint64_t kWordSamples = 64;

  struct Cached {
    bool valid = false;
    uint64_t first_byte = 0;
    uint64_t byte_count = 0;
    std::vector<uint8_t> bytes;
  };

  RawBufferSignalView() = default;

  bool relocate(uint32_t channel, uint64_t byte) const {
    Cached& c = cache_[channel];
    const auto records = buffer_->indexRange(byte * 8, byte * 8 + 1);
    const IndexRecord& rec = records.front();
    const uint64_t window_first_byte = rec.first_sample_index / 8;
    const uint64_t window_bytes = (uint64_t{rec.num_samples} + 7) / 8;
    if (auto r = buffer_->read(channel, window_first_byte,
                               std::span<uint8_t>(c.bytes.data(), static_cast<size_t>(window_bytes)));
        !r) {
      c.valid = false;
      c.byte_count = 0;
      fail(r.error());
      return false;
    }
    c.first_byte = window_first_byte;
    c.byte_count = window_bytes;
    c.valid = true;
    return true;
  }

  bool ensureCached(uint32_t channel, uint64_t byte) const {
    const Cached& c = cache_[channel];
    if (c.valid && byte >= c.first_byte && byte < c.first_byte + c.byte_count) return true;
    return relocate(channel, byte);
  }

  std::optional<uint8_t> byteAt(uint32_t channel, uint64_t byte) const {
    if (!ensureCached(channel, byte)) return std::nullopt;
    const Cached& c = cache_[channel];
    return c.bytes[static_cast<size_t>(byte - c.first_byte)];
  }

  static uint64_t timeMaskUpTo(uint64_t n) {
    return n >= 64 ? (std::numeric_limits<uint64_t>::max)() : ((uint64_t{1} << n) - 1);
  }

  static uint64_t edgeMaskOf(uint64_t w, uint64_t carry, decode::EdgeKind edge) {
    const uint64_t changed = w ^ ((w << 1) | carry);
    if (edge == decode::EdgeKind::Any) return changed;
    return edge == decode::EdgeKind::Rising ? (changed & w) : (changed & ~w);
  }

  static uint64_t wordAt(const uint8_t* bytes, uint64_t word, uint64_t samples) {
    uint64_t w = 0;
    const uint64_t left = (samples - word * kWordSamples + 7) / 8;
    std::memcpy(&w, bytes + word * sizeof w, static_cast<size_t>((std::min)(left, uint64_t{sizeof w})));
    return w;
  }

  static uint64_t skipWordsOf(uint64_t fill, const uint8_t* bytes, uint64_t word, uint64_t whole_words) {
    constexpr uint64_t kAtOnce = 8;
    for (; word + kAtOnce <= whole_words; word += kAtOnce) {
      uint64_t w[kAtOnce];
      std::memcpy(w, bytes + word * sizeof fill, sizeof w);
      uint64_t other = 0;
      for (const uint64_t each : w) other |= each ^ fill;
      if (other != 0) break;
    }
    return word;
  }

  static std::optional<uint64_t> edgeWithin(const uint8_t* bytes, uint64_t from, uint64_t samples, bool before,
                                            decode::EdgeKind edge) {
    uint64_t word = from / kWordSamples;
    uint64_t wanted = ~timeMaskUpTo(from % kWordSamples);
    uint64_t carry = before ? 1 : 0;
    while (word * kWordSamples < samples) {
      const uint64_t w = wordAt(bytes, word, samples);
      const uint64_t inside = timeMaskUpTo(samples - word * kWordSamples);
      if (const uint64_t found = edgeMaskOf(w, carry, edge) & wanted & inside; found != 0) {
        return word * kWordSamples + static_cast<uint64_t>(std::countr_zero(found));
      }
      wanted = ~uint64_t{0};
      carry = w >> 63;
      word = skipWordsOf(carry != 0 ? ~uint64_t{0} : 0, bytes, word + 1, samples / kWordSamples);
    }
    return std::nullopt;
  }

  bool failed() const { return !read_error_.empty(); }

  void fail(const std::string& why) const {
    if (read_error_.empty()) read_error_ = std::format("capture could not be read: {}", why);
  }

  const RawCaptureBuffer* buffer_ = nullptr;
  CaptureExtent extent_;
  ExtentTail tail_ = ExtentTail::Exact;
  mutable std::string read_error_;
  mutable std::vector<Cached> cache_;
};

}
