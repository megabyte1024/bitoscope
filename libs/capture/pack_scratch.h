/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "pulse_segment.h"
#include "segment_codec.h"

namespace bitoscope::capture {

class RawCaptureBuffer;

struct PackedSegment {
  SegmentCodec codec = SegmentCodec::None;
  uint32_t payload_crc32c = 0;
  std::span<const uint8_t> bytes;
};

class PackScratch {
 public:
  PackScratch() = default;

  static std::expected<PackScratch, std::string> create(uint32_t channels, uint32_t samples_per_window,
                                                        bool pyramid = false);

  uint32_t channels() const { return channels_; }
  uint64_t bucketBytes() const { return bucket_bytes_; }
  uint64_t roomBytes() const { return packed_bytes_ + pulse_bytes_ + bucket_bytes_; }
  uint64_t heldBytes() const { return roomBytes() + segments_.capacity() * sizeof(PackedSegment); }

 private:
  friend class RawCaptureBuffer;

  uint32_t channels_ = 0;
  uint64_t region_bytes_ = 0;
  std::unique_ptr<uint8_t[]> packed_;
  uint64_t packed_bytes_ = 0;
  std::vector<PackedSegment> segments_;
  PulseSegmentPacker pulses_;
  uint64_t pulse_bytes_ = 0;
  std::unique_ptr<uint8_t[]> buckets_;
  uint64_t bucket_bytes_ = 0;
  std::vector<uint8_t> unpacked_runs_;

  std::span<uint8_t> room(uint32_t channel) const {
    return {packed_.get() + uint64_t{channel} * region_bytes_, static_cast<size_t>(region_bytes_)};
  }
  std::span<uint8_t> buckets() const { return {buckets_.get(), static_cast<size_t>(bucket_bytes_)}; }
};

}
