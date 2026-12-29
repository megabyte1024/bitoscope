/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_shape.h"

namespace bitoscope::gui_trigger {

using trigger_row::EdgeKind;
using trigger_row::Level;

namespace {

struct Levels {
  bool low = false;
  bool high = false;
};

Levels levelsBefore(Shape shape) {
  return {allows(shape, false, false) || allows(shape, false, true),
          allows(shape, true, false) || allows(shape, true, true)};
}

Levels levelsAfter(Shape shape, Levels from = {true, true}) {
  return {(from.low && allows(shape, false, false)) || (from.high && allows(shape, true, false)),
          (from.low && allows(shape, false, true)) || (from.high && allows(shape, true, true))};
}

bool meet(Levels one, Levels other) { return (one.low && other.low) || (one.high && other.high); }

}

Shape operator&(Shape one, Shape other) {
  return static_cast<Shape>(static_cast<uint8_t>(one) & static_cast<uint8_t>(other));
}

bool allows(Shape shape, bool highBefore, bool high) {
  const uint8_t change = highBefore ? (high ? shape_bits::kHighToHigh : shape_bits::kHighToLow)
                                    : (high ? shape_bits::kLowToHigh : shape_bits::kLowToLow);
  return (static_cast<uint8_t>(shape) & change) != 0;
}

bool isEdge(Shape shape) { return shape == Shape::Rising || shape == Shape::Falling || shape == Shape::Either; }

Shape levelShape(Level level) { return level == Level::Low ? Shape::Low : Shape::High; }

Shape levelBefore(Level level) { return level == Level::Low ? Shape::LowBefore : Shape::HighBefore; }

Shape edgeInto(Level level) { return level == Level::Low ? Shape::Falling : Shape::Rising; }

Shape edgeOutOf(Level level) { return level == Level::Low ? Shape::Rising : Shape::Falling; }

Shape edgeShape(EdgeKind kind) {
  if (kind == EdgeKind::Rising) return Shape::Rising;
  return kind == EdgeKind::Falling ? Shape::Falling : Shape::Either;
}

Shape withoutEdge(EdgeKind kind) {
  if (kind == EdgeKind::Rising) return Shape::NoRising;
  return kind == EdgeKind::Falling ? Shape::NoFalling : Shape::NoEdge;
}

bool nextToEachOther(Shape before, Shape after) { return meet(levelsAfter(before), levelsBefore(after)); }

bool timeCanPass(Shape before, Shape gap, Shape after) {
  return meet(levelsAfter(gap, levelsAfter(before)), levelsBefore(after));
}

}
