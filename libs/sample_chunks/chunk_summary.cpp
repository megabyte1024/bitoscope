/*
 * SPDX-License-Identifier: MIT
 */

#include "chunk_summary.h"

#include <format>

#include "numbers_as_text.h"

namespace bitoscope::host {

std::string formatChunkSummary(std::string_view driver_device_id, const ChunkSummary& summary) {
  using display_text::withThousands;
  std::string line = std::format("[{}] la.acquisition: {} chunk(s), {} samples @ {} (last index {})", driver_device_id,
                                 withThousands(summary.chunks), withThousands(summary.samples),
                                 display_text::formatFrequency(summary.sample_rate_milli_hz),
                                 withThousands(summary.last_first_sample_index));
  if (summary.missing_samples > 0) {
    line += std::format(", {} samples MISSING ({} in total)", withThousands(summary.missing_samples),
                        withThousands(summary.total_missing_samples));
  }
  return line;
}

}
