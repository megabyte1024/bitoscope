/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "capture_extent.h"
#include "row_search.h"
#include "raw_capture_buffer.h"

namespace bitoscope::capture {

class CaptureLineSource final : public trigger_row::LineSource {
 public:
  static std::expected<CaptureLineSource, std::string> create(const RawCaptureBuffer& buffer, CaptureExtent extent);

  uint64_t samples() const override { return samples_; }
  uint64_t pieceSamples(uint64_t firstSample) const override;
  std::expected<void, std::string> read(uint32_t place, uint64_t firstSample,
                                        std::span<uint8_t> packed) const override;

 private:
  struct Window {
    uint64_t first = 0;
    uint64_t samples = 0;
    std::vector<uint8_t> bytes;
  };

  CaptureLineSource(const RawCaptureBuffer& buffer, uint64_t first, uint64_t samples);

  std::expected<void, std::string> load(uint32_t place, uint64_t sample) const;

  const RawCaptureBuffer* buffer_;
  uint64_t first_;
  uint64_t samples_;
  mutable std::vector<Window> windows_;
};

}
