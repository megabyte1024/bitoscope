/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::minimum_processor {

struct ProcessorRegisters {
  uint32_t features = 0;
  uint32_t extendedFeatures = 0;
};

ProcessorRegisters registersOfThisProcessor();

}
