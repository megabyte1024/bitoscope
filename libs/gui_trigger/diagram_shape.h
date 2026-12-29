/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "row_spec.h"

namespace bitoscope::gui_trigger {

namespace shape_bits {
inline constexpr uint8_t kLowToLow = 1;
inline constexpr uint8_t kLowToHigh = 2;
inline constexpr uint8_t kHighToLow = 4;
inline constexpr uint8_t kHighToHigh = 8;
}

enum class Shape : uint8_t {
  Never = 0,
  StaysLow = shape_bits::kLowToLow,
  Rising = shape_bits::kLowToHigh,
  Falling = shape_bits::kHighToLow,
  StaysHigh = shape_bits::kHighToHigh,
  Low = StaysLow | Falling,
  High = StaysHigh | Rising,
  LowBefore = StaysLow | Rising,
  HighBefore = StaysHigh | Falling,
  Either = Rising | Falling,
  NoEdge = StaysLow | StaysHigh,
  NoRising = NoEdge | Falling,
  NoFalling = NoEdge | Rising,
  Any = NoEdge | Either,
};

Shape operator&(Shape one, Shape other);

bool allows(Shape shape, bool highBefore, bool high);
bool isEdge(Shape shape);

Shape levelShape(trigger_row::Level level);
Shape levelBefore(trigger_row::Level level);
Shape edgeInto(trigger_row::Level level);
Shape edgeOutOf(trigger_row::Level level);
Shape edgeShape(trigger_row::EdgeKind kind);
Shape withoutEdge(trigger_row::EdgeKind kind);

bool nextToEachOther(Shape before, Shape after);
bool timeCanPass(Shape before, Shape gap, Shape after);

}
