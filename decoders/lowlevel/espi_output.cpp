/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_output.h"

#include <cstddef>
#include <span>

namespace bitoscope::decoders_lowlevel {

void EspiOutput::emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value) {
  if (end >= floor_) out_.emit(begin, end, row, cls, value);
}

void EspiOutput::text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words) {
  if (end < floor_) return;
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(words.data()), words.size()));
}

bool EspiCrcCheck::reports(EspiSide side, bool right) {
  bool& seen = seenRight_[static_cast<size_t>(side)];
  const bool reported = !right && on_.value_or(seen);
  seen = seen || right;
  return reported;
}

}
