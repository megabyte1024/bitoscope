/*
 * SPDX-License-Identifier: MIT
 */

#include "reached_text.h"

#include <algorithm>
#include <cstddef>
#include <format>

#include "numbers_as_text.h"

namespace bitoscope::trigger_row {

StepCounts stepCounts(std::span<const uint64_t> reached) {
  StepCounts counts;
  counts.steps = static_cast<uint32_t>((std::min)(reached.size(), kMaxSteps));
  std::copy_n(reached.begin(), counts.steps, counts.reached.begin());
  return counts;
}

std::string reachedText(std::span<const uint64_t> reached) {
  std::string text;
  for (size_t i = 0; i < reached.size(); ++i) {
    if (i != 0) text += ", ";
    const uint64_t count = reached[i];
    const std::string times = count == 0   ? std::string("never seen")
                              : count == 1 ? std::string("seen once")
                                           : std::format("seen {} times", display_text::withThousands(count));
    text += std::format("step {} {}", i + 1, times);
  }
  return text;
}

}
