/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::acquisition {

inline constexpr uint64_t kWaitAfterFailureMs = 1000;
inline constexpr uint32_t kFailuresInARow = 10;

}
