/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::decoders_lowlevel {

struct TraceByte {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint8_t value = 0;
};

}
