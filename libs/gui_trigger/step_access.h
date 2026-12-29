/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <optional>
#include <variant>
#include <vector>

#include "trigger_places.h"

namespace bitoscope::gui_trigger {

struct LineSlot {
  trigger_row::LineId* line = nullptr;
  trigger_row::Level* level = nullptr;
  trigger_row::EdgeKind* edge = nullptr;
};

struct TimeSlot {
  trigger_row::Duration* always = nullptr;
  std::optional<trigger_row::Duration>* optional = nullptr;
  int64_t* read = nullptr;
};

using LineList = std::variant<std::monostate, std::vector<trigger_row::LineEdge>*,
                              std::vector<trigger_row::LineLevel>*, std::vector<trigger_row::LineId>*>;

trigger_row::PlainStep* plainIn(trigger_row::Step& step, const std::optional<size_t>& part);
trigger_row::PlainStep* plainIn(trigger_row::RowSpec& row, const StepPlace& place);

trigger_row::Pattern* patternIn(trigger_row::PlainStep& plain);
const trigger_row::Pattern* patternIn(const trigger_row::PlainStep& plain);
trigger_row::Width* widthIn(trigger_row::PlainStep& plain);
const trigger_row::Width* widthIn(const trigger_row::PlainStep& plain);

LineList listIn(trigger_row::RowSpec& row, const StepPlace& place, LineRole role);
std::vector<LineSlot> slotsIn(trigger_row::RowSpec& row, const StepPlace& place, LineRole role);
bool needsLineOf(trigger_row::RowSpec& row, const LinePlace& place);
TimeSlot timeIn(trigger_row::RowSpec& row, const StepPlace& place, TimeRole role);

std::optional<trigger_row::LineId> lineOn(trigger_row::RowSpec& row, const std::optional<Lane>& lane);

void forEachLine(trigger_row::RowSpec& row, const std::function<void(trigger_row::LineId&)>& visit);
void forEachLine(trigger_row::Step& step, const std::function<void(trigger_row::LineId&)>& visit);

}
