/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

namespace bitoscope::cli {

inline constexpr int kExitComplete = 0;

inline constexpr int kExitFailed = 1;

inline constexpr int kExitUsage = 2;

inline constexpr int kExitMemoryFull = 3;

struct Refusal {
  int code = kExitFailed;
  std::string text;
};

}
