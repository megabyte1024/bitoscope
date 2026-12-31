/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>

#include "capture_extent.h"
#include "capture_failure.h"
#include "raw_capture_buffer.h"

namespace bitoscope::capture {

struct AskedAroundTrigger {
  uint64_t before = 0;
  uint64_t after = 0;
};

struct KeptRange {
  uint64_t store_origin = 0;
  uint64_t begin = 0;
  uint64_t end = 0;
  std::optional<uint64_t> trigger;

  uint64_t endInStore() const { return end - store_origin; }
  CaptureExtent extentOf(uint64_t stored_samples) const;

  bool operator==(const KeptRange&) const = default;
};

std::expected<void, CaptureFailure> checkHistoryReaches(uint64_t trigger, AskedAroundTrigger asked, const LiveHistory& held);

std::expected<KeptRange, CaptureFailure> keptAroundTrigger(uint64_t trigger, AskedAroundTrigger asked, uint64_t store_origin,
                                                           const CapturePlan& plan);

}
