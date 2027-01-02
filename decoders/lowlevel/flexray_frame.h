/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct FlexrayBitClock {
  static constexpr uint32_t kFractionBits = 16;

  uint64_t bit = 0;

  uint64_t samples(uint64_t halfBits) const { return halfBits * bit / 2 >> kFractionBits; }
  uint64_t bitsIn(uint64_t count) const { return ((count << kFractionBits) + bit / 2) / bit; }
};

enum class FlexrayChannel : uint8_t { any, a, b };

struct FlexraySetup {
  FlexrayChannel channel = FlexrayChannel::any;
  bool showBits = true;
};

struct FlexrayMark {
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t row = 0;
  uint32_t cls = 0;
  uint64_t value = 0;
  std::string text{};
};

struct FlexrayReading {
  std::vector<FlexrayMark> marks{};
  std::vector<plugin::StreamItem> items{};
  bool provesBitRate = false;
};

enum class FlexrayClosed : uint8_t { byIdle, tooLong, byCaptureEnd };

struct FlexrayElement {
  std::span<const uint64_t> edges{};
  uint64_t known = 0;
  FlexrayClosed closed = FlexrayClosed::byIdle;
};

FlexrayReading readFlexrayFrame(const FlexrayBitClock& clock, const FlexraySetup& setup, const FlexrayElement& element);

}
