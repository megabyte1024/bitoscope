/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::capture {

enum class SegmentCodec : uint8_t { None = 0, Lz4 = 1, Runs = 2, Pulses = 3 };

}
