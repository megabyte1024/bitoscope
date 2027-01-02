/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bitoscope::decoders_lowlevel {

struct EspiWire {
  uint32_t cls = 0;
  uint64_t value = 0;
  std::string text{};
};

std::vector<EspiWire> espiWires(uint8_t index, uint8_t data);

}
