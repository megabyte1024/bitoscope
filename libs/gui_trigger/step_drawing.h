/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "diagram_shape.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

struct CountedEdges {
  trigger_row::EdgeKind edge = trigger_row::EdgeKind::Rising;
  trigger_row::CountRule rule = trigger_row::CountRule::Number;
  uint32_t low = 0;
  uint32_t high = 0;
  bool operator==(const CountedEdges&) const = default;
};

enum class ArrowRule { Shorter, Longer, Exactly, AtLeast, AtMost, Between };

enum class StepBeginning { StepBefore, DrawnThere, EarliestPossible };

struct DecoderRow {
  trigger_row::DecoderId decoder = trigger_row::kNoDecoder;
  std::string row;
  bool operator==(const DecoderRow&) const = default;
};

struct Stroke {
  std::vector<trigger_row::LineId> lines;
  LinePlace place;
  Shape begin = Shape::Any;
  Shape between = Shape::Any;
  Shape end = Shape::Any;
  std::optional<ValueChoice> value;
  std::optional<CountedEdges> count;
  std::optional<DecoderRow> decoder;
};

struct DrawnTime {
  TimeRole role = TimeRole::Main;
  std::optional<TimeRole> highRole;
  ArrowRule rule = ArrowRule::Exactly;
  trigger_row::Duration time;
  trigger_row::Duration high;
};

struct StepDrawing {
  bool exact = true;
  StepPlace place;
  StepBeginning beginning = StepBeginning::StepBefore;
  bool measuresFromStepBefore = false;
  bool endMayBeBeginning = false;
  std::vector<Stroke> strokes;
  std::optional<DrawnTime> time;
};

StepDrawing drawingOf(const trigger_row::RowSpec& row, size_t step);

std::vector<Stroke> whileAndWithout(const trigger_row::Step& step, size_t number);

std::optional<DrawnTime> limitOf(const trigger_row::Step& step);

}
