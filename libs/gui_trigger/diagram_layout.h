/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "diagram.h"
#include "diagram_edit.h"

namespace bitoscope::gui_trigger {

struct Span {
  float left = 0.0f;
  float right = 0.0f;
  float width() const { return right - left; }
  float middle() const { return (left + right) / 2; }
  bool operator==(const Span&) const = default;
};

struct Area {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
  bool contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
  bool operator==(const Area&) const = default;
};

inline constexpr float kNumberStripEm = 2.0f;
inline constexpr float kTimeLevelEm = 1.9f;

enum class Strip { Numbers, Rows, Times };

struct DiagramPlace {
  Strip strip = Strip::Rows;
  Area area;
  DiagramHit hit;
};

struct PlacedTime {
  std::optional<size_t> arrow;
  size_t step = 0;
  Span span;
  Span label;
  size_t level = 0;
};

struct PlacedBlock {
  size_t block = 0;
  Area area;
};

struct PlacedItem {
  Span span;
  ItemChip chip;
  bool operator==(const PlacedItem&) const = default;
};

struct PlacedItems {
  size_t row = 0;
  size_t column = 0;
  std::vector<PlacedItem> items;
  float left() const { return items.front().span.left; }
};

enum class KeepEdges { No, PushRight, Exactly };

struct DiagramMeasures {
  float em = 0.0f;
  float width = 0.0f;
  float rowPitch = 0.0f;
  std::function<float(std::string_view)> textWidth;
  std::string anyTime;
  std::vector<std::string> counts;
  std::vector<float> edges;
  KeepEdges keep = KeepEdges::No;
};

struct DiagramLayout {
  float em = 0.0f;
  float rowPitch = 0.0f;
  std::vector<float> edges;
  std::vector<PlacedTime> times;
  std::vector<PlacedBlock> blocks;
  std::vector<PlacedItems> items;
  std::vector<DiagramPlace> places;
  size_t timeLevels = 1;

  float width() const { return edges.back(); }
  float column(size_t column) const { return edges[column]; }
  Span gap(size_t gap) const { return {gap == 0 ? 0.0f : edges[gap - 1], edges[gap]}; }
  Span band(size_t row) const;
  const PlacedItems* itemsAt(size_t row, size_t column) const;
  float stubBefore(size_t column) const;
  float stubAfter(size_t column) const;
};

float rowPitchFor(float height, size_t rows, float em);

DiagramLayout layoutOf(const Diagram& diagram, const DiagramMeasures& measures);

std::optional<size_t> placeAt(const DiagramLayout& layout, Strip strip, float x, float y);

std::optional<DiagramHit> dropAt(const DiagramLayout& layout, const Diagram& diagram, Strip strip, float x, float y,
                                 const std::optional<DiagramHit>& from = std::nullopt);

}
