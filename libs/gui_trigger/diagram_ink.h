/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "diagram.h"
#include "diagram_layout.h"

namespace bitoscope::gui_trigger {

struct InkLine {
  float x1 = 0.0f;
  float y1 = 0.0f;
  float x2 = 0.0f;
  float y2 = 0.0f;
  bool operator==(const InkLine&) const = default;
};

struct InkText {
  Span span;
  std::string text;
  bool problem = false;
  bool onPattern = false;
  bool operator==(const InkText&) const = default;
};

struct RowInk {
  std::vector<Span> hatched;
  std::vector<Span> clocks;
  std::vector<Span> never;
  std::vector<InkLine> lines;
  std::vector<InkText> values;
  std::vector<InkText> texts;
  std::vector<PlacedItem> items;
  std::vector<Span> covers;
};

RowInk inkOf(const Diagram& diagram, size_t row, const DiagramLayout& layout,
             const std::function<float(std::string_view)>& textWidth, const std::vector<bool>* only = nullptr);

}
