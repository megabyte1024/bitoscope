/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "duration.h"

namespace bitoscope::trigger_file {

struct TimeUnit {
  std::string_view name;
  uint64_t picoseconds;
};

inline constexpr std::array<TimeUnit, 7> kTimeUnits{{{"ps", 1},
                                                     {"ns", 1'000},
                                                     {"us", 1'000'000},
                                                     {"ms", 1'000'000'000},
                                                     {"s", 1'000'000'000'000},
                                                     {"min", 60'000'000'000'000},
                                                     {"h", 3'600'000'000'000'000}}};

std::expected<trigger_row::Duration, std::string> parseDuration(std::string_view text);

std::string durationText(trigger_row::Duration duration);

}
