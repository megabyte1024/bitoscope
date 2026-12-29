/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "duration.h"
#include "row_spec.h"
#include "value_choice.h"

namespace bitoscope::gui_trigger {

using trigger_row::StepKind;
using trigger_row::kStepKinds;
using trigger_row::kindOf;
using trigger_sentence::ValueChoice;
using trigger_sentence::ValueRule;

struct Lane {
  uint32_t channel = 0;
  std::string_view name;
};

struct StepPlace {
  size_t step = 0;
  std::optional<size_t> part = std::nullopt;
  bool operator==(const StepPlace&) const = default;
};

enum class LineRole { Main, AtEdge, Bus, Data, Counted, While, Without, Decoder };

struct LinePlace {
  StepPlace step;
  LineRole role = LineRole::Main;
  size_t index = 0;
  bool operator==(const LinePlace&) const = default;
};

struct LineFact {
  trigger_row::LineId line = trigger_row::kNoLine;
  std::optional<trigger_row::Level> level;
  std::optional<trigger_row::EdgeKind> edge;
  bool operator==(const LineFact&) const = default;
};

enum class TimeRole { Main, WidthLow, WidthHigh, Pause, Setup, Hold, AllWithin, Read, Within, NotBefore };

const trigger_row::PlainStep* plainAt(const trigger_row::RowSpec& row, const StepPlace& place);

std::optional<StepKind> kindAt(const trigger_row::RowSpec& row, const StepPlace& place);

std::vector<LineFact> linesAt(const trigger_row::RowSpec& row, const StepPlace& place, LineRole role);

bool lineCanGo(const trigger_row::RowSpec& row, const LinePlace& place);

const trigger_row::Pattern* patternAt(const trigger_row::RowSpec& row, const StepPlace& place);
const trigger_row::Width* widthAt(const trigger_row::RowSpec& row, const StepPlace& place);

std::optional<trigger_row::Duration> timeAt(const trigger_row::RowSpec& row, const StepPlace& place, TimeRole role);

}
