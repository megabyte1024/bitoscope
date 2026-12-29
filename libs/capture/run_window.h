/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "segment_codec.h"

namespace bitoscope::capture {

enum class RunPacking : uint8_t { AsPulses, AsTheyCame };

struct RunChannel {
  SegmentCodec codec = SegmentCodec::Runs;
  std::span<const uint8_t> bytes;
};

struct RunWindow {
  uint64_t first_sample = 0;
  uint32_t num_samples = 0;
  uint32_t kept_samples = 0;
  std::span<const RunChannel> channels;
};

class HeldRunWindow {
 public:
  std::expected<void, std::string> reserve(uint32_t channels, uint32_t samples_per_window);
  std::expected<void, std::string> hold(const RunWindow& window);
  uint64_t roomBytes() const { return uint64_t{channel_bytes_} * channels_.size(); }
  RunWindow window() const { return {first_sample_, num_samples_, kept_samples_, channels_}; }

 private:
  uint64_t first_sample_ = 0;
  uint32_t num_samples_ = 0;
  uint32_t kept_samples_ = 0;
  size_t channel_bytes_ = 0;
  std::unique_ptr<uint8_t[]> bytes_;
  std::vector<RunChannel> channels_;
};

}
