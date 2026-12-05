/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "pack_scratch.h"
#include "run_segment.h"

namespace bitoscope::capture {

struct RunChannel {
  SegmentCodec codec = SegmentCodec::Runs;
  std::span<const uint8_t> bytes;
};

struct RunWindow {
  uint64_t first_sample = 0;
  uint32_t num_samples = 0;
  std::span<const RunChannel> channels;
};

class RunWindowAssembler {
 public:
  using Emit = std::function<std::expected<void, std::string>(const RunWindow&)>;

  static std::expected<RunWindowAssembler, std::string> create(uint32_t channels, uint32_t samples_per_window);

  std::expected<void, std::string> add(uint64_t first_sample, uint64_t num_samples,
                                       std::span<const std::span<const uint8_t>> segments, const Emit& emit);

  std::expected<void, std::string> flush(const Emit& emit);

 private:
  RunWindowAssembler(uint32_t channels, uint32_t samples_per_window);

  std::expected<void, std::string> emitWindow(uint64_t window_bytes, const Emit& emit);
  void dropTaken();

  uint32_t channels_ = 0;
  uint32_t window_bytes_ = 0;
  uint64_t next_sample_ = 0;
  uint64_t window_start_ = 0;
  uint64_t pending_bytes_ = 0;
  std::vector<std::vector<uint8_t>> pending_;
  std::vector<RunSegmentCursor> cursor_;
  std::vector<std::vector<uint8_t>> heads_;
  std::vector<std::vector<uint8_t>> raw_;
  std::vector<RunChannel> out_;
};

}
