/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_line_source.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <new>

namespace bitoscope::capture {

namespace {

void copyBit(std::span<const uint8_t> from, uint64_t fromBit, std::span<uint8_t> to, uint64_t toBit) {
  const auto mask = static_cast<uint8_t>(1u << (toBit % 8));
  uint8_t& byte = to[static_cast<size_t>(toBit / 8)];
  const bool set = ((from[static_cast<size_t>(fromBit / 8)] >> (fromBit % 8)) & 1u) != 0;
  byte = static_cast<uint8_t>(set ? byte | mask : byte & ~mask);
}

void copyBits(std::span<const uint8_t> from, uint64_t fromBit, std::span<uint8_t> to, uint64_t toBit,
              uint64_t count) {
  for (; count != 0 && toBit % 8 != 0; ++fromBit, ++toBit, --count) copyBit(from, fromBit, to, toBit);
  const auto bytes = static_cast<size_t>(count / 8);
  const auto shift = static_cast<unsigned>(fromBit % 8);
  const uint8_t* in = from.data() + fromBit / 8;
  uint8_t* out = to.data() + toBit / 8;
  if (shift == 0 && bytes != 0) {
    std::memcpy(out, in, bytes);
  } else {
    for (size_t i = 0; i < bytes; ++i) out[i] = static_cast<uint8_t>((in[i] >> shift) | (in[i + 1] << (8 - shift)));
  }
  for (uint64_t i = bytes * uint64_t{8}; i < count; ++i) copyBit(from, fromBit + i, to, toBit + i);
}

}

std::expected<CaptureLineSource, std::string> CaptureLineSource::create(const RawCaptureBuffer& buffer,
                                                                        CaptureExtent extent) {
  const uint64_t stored = buffer.readableSampleCount();
  const uint64_t samples = extent.first_sample < stored ? (std::min)(extent.count, stored - extent.first_sample) : 0;
  try {
    CaptureLineSource source(buffer, extent.first_sample, samples);
    source.windows_.resize(buffer.plan().channels());
    for (Window& window : source.windows_) window.bytes.reserve((buffer.plan().samplesPackedTogether() + 7) / 8);
    return source;
  } catch (const std::bad_alloc&) {
    return std::unexpected("not enough memory to read capture");
  }
}

CaptureLineSource::CaptureLineSource(const RawCaptureBuffer& buffer, uint64_t first, uint64_t samples)
    : buffer_(&buffer), first_(first), samples_(samples) {}

uint64_t CaptureLineSource::pieceSamples(uint64_t) const { return buffer_->plan().samplesPackedTogether(); }

std::expected<void, std::string> CaptureLineSource::read(uint32_t place, uint64_t firstSample,
                                                         std::span<uint8_t> packed) const {
  if (place >= windows_.size()) {
    return std::unexpected(std::format("channel {} does not exist, capture has {}", place, windows_.size()));
  }
  if (firstSample % 8 != 0 || firstSample >= samples_) {
    return std::unexpected(std::format("cannot read from sample {}, capture has {}", firstSample, samples_));
  }
  const uint64_t count = (std::min)(uint64_t{packed.size()} * 8, samples_ - firstSample);
  const Window& window = windows_[place];
  for (uint64_t done = 0; done < count;) {
    const uint64_t sample = first_ + firstSample + done;
    if (sample < window.first || sample - window.first >= window.samples) {
      if (auto loaded = load(place, sample); !loaded) return loaded;
    }
    const uint64_t here = (std::min)(count - done, window.first + window.samples - sample);
    copyBits(window.bytes, sample - window.first, packed, done, here);
    done += here;
  }
  return {};
}

std::expected<void, std::string> CaptureLineSource::load(uint32_t place, uint64_t sample) const {
  Window& window = windows_[place];
  window.samples = 0;
  const std::optional<IndexRecord> record = buffer_->windowAt(sample);
  if (!record) return std::unexpected(std::format("sample {} is not stored", buffer_->describeSample(sample)));
  window.bytes.resize((record->num_samples + 7) / 8);
  const auto whole = buffer_->readWholeWindow(place, record->first_sample_index, window.bytes);
  if (!whole) return std::unexpected(whole.error());
  if (!*whole) {
    if (auto read = buffer_->read(place, record->first_sample_index / 8, window.bytes); !read) return read;
  }
  window.first = record->first_sample_index;
  window.samples = record->num_samples;
  return {};
}

}
