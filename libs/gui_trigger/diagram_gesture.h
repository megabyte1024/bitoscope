/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <vector>

#include "diagram_edit.h"

namespace bitoscope::gui_trigger {

struct DiagramPointer {
  std::optional<DiagramHit> over;
  std::optional<DiagramHit> drop;
  float x = 0.0f;
  float y = 0.0f;
  bool down = false;
  bool escape = false;
};

struct DiagramAsk {
  DiagramHit from;
  std::optional<DiagramHit> to;
  bool dragged = false;
  bool operator==(const DiagramAsk&) const = default;
};

class DiagramGesture {
 public:
  explicit DiagramGesture(float threshold = 0.0f) : threshold_(threshold) {}

  std::optional<DiagramAsk> follow(const DiagramPointer& pointer);
  void setThreshold(float threshold) { threshold_ = threshold; }
  bool applies() const { return applies_; }
  bool dragging() const { return phase_ == Phase::Dragged; }
  const std::optional<DiagramHit>& from() const { return from_; }
  std::vector<float> places() const;

 private:
  enum class Phase { Over, Pressed, Dragged };

  Phase phase_ = Phase::Over;
  std::optional<DiagramHit> from_;
  float threshold_;
  float pressX_ = 0.0f;
  float pressY_ = 0.0f;
  float x_ = 0.0f;
  bool wasDown_ = false;
  bool applies_ = false;
};

}
