/*
 * SPDX-License-Identifier: MIT
 */

#include <algorithm>
#include <cstdint>
#include <optional>

#include "capture_allocator.h"

namespace bitoscope::capture {

namespace {

struct SegmentsInBlocks {
  uint64_t block_bytes = 0;
  uint64_t segment_bytes = 0;
  uint64_t in_whole_block = 0;
  uint64_t all = 0;

  uint64_t endOf(uint64_t segments) const {
    if (segments == 0) return 0;
    const uint64_t last = segments - 1;
    return last / in_whole_block * block_bytes + (last % in_whole_block + 1) * segment_bytes;
  }
};

SegmentsInBlocks segmentsIn(const Reservation& reservation, uint64_t segment_bytes) {
  SegmentsInBlocks fit;
  fit.block_bytes = reservation.blockBytes();
  fit.segment_bytes = segment_bytes;
  fit.in_whole_block = fit.block_bytes / segment_bytes;
  const uint64_t last_block = reservation.blockCount() - 1;
  fit.all = last_block * fit.in_whole_block + reservation.blockSize(last_block) / segment_bytes;
  return fit;
}

}

uint64_t guaranteedSamples(const Reservation& reservation) {
  const CapturePlan& plan = reservation.plan;
  if (reservation.blockCount() == 0 || plan.channels() == 0) return 0;
  const uint64_t together = plan.samplesPackedTogether();
  const SegmentsInBlocks fit = segmentsIn(reservation, together / 8);
  const uint64_t whole = (std::min)(fit.all / plan.channels(), plan.totalSamples() / together);
  const uint64_t stored = whole * together;
  const uint64_t rest = (std::min)(together, plan.totalSamples() - stored);
  const auto fitsBehind = [&](uint64_t samples) {
    uint64_t cursor = fit.endOf(whole * plan.channels());
    for (uint32_t c = 0; c < plan.channels(); ++c) {
      const std::optional<uint64_t> at = reservation.place(cursor, (samples + 7) / 8);
      if (!at) return false;
      cursor = *at + (samples + 7) / 8;
    }
    return true;
  };
  uint64_t behind = 0;
  while (behind < rest) {
    const uint64_t more = (std::min)(behind + plan.samplesPerWindow(), rest);
    if (!fitsBehind(more)) break;
    behind = more;
  }
  return stored + behind;
}

}
