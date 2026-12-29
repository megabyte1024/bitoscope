/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include "row_spec.h"

namespace bitoscope::trigger_row {

struct StepCounts {
  std::array<uint64_t, kMaxSteps> reached{};
  uint32_t steps = 0;
  std::span<const uint64_t> view() const { return {reached.data(), steps}; }
  bool operator==(const StepCounts&) const = default;
};

StepCounts stepCounts(std::span<const uint64_t> reached);

std::string reachedText(std::span<const uint64_t> reached);

}
