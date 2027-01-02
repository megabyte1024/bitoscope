/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "mipi_lines.h"

namespace bitoscope::decoders_lowlevel {

struct SpmiArbitrationWon {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t cls = 0;
  uint32_t target = 0;
};

class SpmiArbitration {
 public:
  void start(uint64_t begin);
  void stop() { begin_.reset(); }
  uint64_t oldestOpen() const { return begin_.value_or(UINT64_MAX); }

  std::optional<SpmiArbitrationWon> take(const MipiBit& bit);

 private:
  std::optional<uint64_t> begin_;
  uint32_t value_ = 0;
  uint32_t count_ = 0;
};

}
