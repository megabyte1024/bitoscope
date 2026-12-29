/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_gesture.h"

#include <algorithm>
#include <cmath>

namespace bitoscope::gui_trigger {

std::optional<DiagramAsk> DiagramGesture::follow(const DiagramPointer& pointer) {
  const bool pressed = pointer.down && !wasDown_;
  wasDown_ = pointer.down;
  applies_ = false;
  x_ = pointer.x;
  if (phase_ == Phase::Over) {
    if (!pressed) {
      if (pointer.down || !pointer.over) return std::nullopt;
      return DiagramAsk{*pointer.over, std::nullopt, false};
    }
    if (!pointer.over) return std::nullopt;
    phase_ = Phase::Pressed;
    from_ = pointer.over;
    pressX_ = pointer.x;
    pressY_ = pointer.y;
  }
  if (pointer.escape) {
    phase_ = Phase::Over;
    return std::nullopt;
  }
  const bool moved = std::hypot(pointer.x - pressX_, pointer.y - pressY_) > threshold_;
  if (phase_ == Phase::Pressed && moved && pointer.down) phase_ = Phase::Dragged;
  if (phase_ == Phase::Dragged) {
    if (!pointer.down) {
      phase_ = Phase::Over;
      applies_ = pointer.drop.has_value();
    }
    return DiagramAsk{*from_, pointer.drop, true};
  }
  if (!pointer.down) {
    phase_ = Phase::Over;
    applies_ = pointer.over == from_;
  }
  return DiagramAsk{*from_, std::nullopt, false};
}

std::vector<float> DiagramGesture::places() const {
  return {(std::min)(pressX_, x_), (std::max)(pressX_, x_)};
}

}
