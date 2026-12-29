/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::capture {

struct EditsInFile {
  uint32_t view = 0;
  uint32_t decoders = 0;
  bool operator==(const EditsInFile&) const = default;
};

}
