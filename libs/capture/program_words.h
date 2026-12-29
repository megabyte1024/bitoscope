/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace bitoscope::capture {

struct ProgramWords {
  std::string_view fewer_channels = "fewer channels";
  std::string_view lower_rate = "lower rate";
  std::string_view shorter_capture = "shorter capture";
  std::string_view shorter_pre_trigger = "shorter pre-trigger";
  std::string_view larger_budget{};
  std::string_view smaller_reserve{};
  std::string_view fewer_packers{};
  std::string_view smaller_ring{};
  std::string_view trigger_timeout{};
};

inline constexpr ProgramWords kNothingToChange{.fewer_channels = {}, .lower_rate = {}, .shorter_capture = {},
                                               .shorter_pre_trigger = {}};

std::string useOneOrFreeMemory(std::initializer_list<std::string_view> means);

}
