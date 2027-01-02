/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "flexray_frame.h"

namespace bitoscope::decoders_lowlevel {

struct FlexrayField {
  size_t first = 0;
  size_t count = 0;
};

inline constexpr size_t kFlexrayHeaderBytes = 5;
inline constexpr size_t kFlexrayCrcBytes = 3;

inline constexpr FlexrayField kFlexrayReserved{0, 1};
inline constexpr FlexrayField kFlexrayPreamble{1, 1};
inline constexpr FlexrayField kFlexrayNullIndicator{2, 1};
inline constexpr FlexrayField kFlexraySync{3, 1};
inline constexpr FlexrayField kFlexrayStartup{4, 1};
inline constexpr FlexrayField kFlexrayId{5, 11};
inline constexpr FlexrayField kFlexrayLength{16, 7};
inline constexpr FlexrayField kFlexrayHeaderCrcField{23, 11};
inline constexpr FlexrayField kFlexrayCycle{34, 6};

class FlexrayHeader {
 public:
  explicit FlexrayHeader(std::span<const uint8_t> bytes) : bytes_(bytes) {}

  bool has(FlexrayField field) const { return field.first + field.count <= 8 * bytes_.size(); }
  uint32_t value(FlexrayField field) const;

 private:
  std::span<const uint8_t> bytes_;
};

uint32_t flexrayHeaderCrc(std::span<const uint8_t> bytes);
uint32_t flexrayFrameCrc(std::span<const uint8_t> bytes, FlexrayChannel channel);
uint32_t flexrayFrameCrcOf(std::span<const uint8_t> frame);

}
