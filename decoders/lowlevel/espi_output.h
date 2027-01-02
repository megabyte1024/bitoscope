/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class EspiOutput {
 public:
  explicit EspiOutput(plugin::Annotations& out) : out_(out) {}

  void muteResultsEndingBefore(uint64_t sample) { floor_ = sample; }
  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value);
  void text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words);

 private:
  plugin::Annotations& out_;
  uint64_t floor_ = 0;
};

enum class EspiSide : uint8_t { controller, target };

class EspiCrcCheck {
 public:
  void switched(bool on) { on_ = on; }
  bool reports(EspiSide side, bool right);

 private:
  std::optional<bool> on_{};
  std::array<bool, 2> seenRight_{};
};

}
