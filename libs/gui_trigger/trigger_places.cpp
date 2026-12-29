/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_places.h"

#include <cstdint>
#include <variant>

#include "step_access.h"
#include "unfinished_step.h"
#include "magnitude.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::onlyStep;

const PlainStep* plainAt(const RowSpec& row, const StepPlace& place) {
  if (place.step >= row.steps.size()) return nullptr;
  const Step& step = row.steps[place.step];
  const auto* any = std::get_if<AnyOfStep>(&step.kind);
  if (!place.part) return std::get_if<PlainStep>(&step.kind);
  return any != nullptr && *place.part < any->parts.size() ? &any->parts[*place.part] : nullptr;
}

std::optional<StepKind> kindAt(const RowSpec& row, const StepPlace& place) {
  if (const PlainStep* plain = plainAt(row, place)) return kindOf(*plain);
  if (place.step < row.steps.size() && !place.part) return StepKind::AnyOf;
  return std::nullopt;
}

std::vector<LineFact> linesAt(const RowSpec& row, const StepPlace& place, LineRole role) {
  RowSpec one = onlyStep(row, place.step);
  std::vector<LineFact> facts;
  for (const LineSlot& slot : slotsIn(one, {0, place.part}, role)) {
    LineFact fact{*slot.line, std::nullopt, std::nullopt};
    if (slot.level != nullptr) fact.level = *slot.level;
    if (slot.edge != nullptr) fact.edge = *slot.edge;
    facts.push_back(fact);
  }
  return facts;
}

bool lineCanGo(const RowSpec& row, const LinePlace& place) {
  RowSpec one = onlyStep(row, place.step.step);
  const LinePlace there{{0, place.step.part}, place.role, place.index};
  const LineList list = listIn(one, there.step, there.role);
  const size_t lines = slotsIn(one, there.step, there.role).size();
  if (std::holds_alternative<std::monostate>(list) || there.index >= lines) return false;
  return lines > 1 || !needsLineOf(one, there);
}

const Pattern* patternAt(const RowSpec& row, const StepPlace& place) {
  const PlainStep* plain = plainAt(row, place);
  return plain != nullptr ? patternIn(*plain) : nullptr;
}

const Width* widthAt(const RowSpec& row, const StepPlace& place) {
  const PlainStep* plain = plainAt(row, place);
  return plain != nullptr ? widthIn(*plain) : nullptr;
}

std::optional<Duration> timeAt(const RowSpec& row, const StepPlace& place, TimeRole role) {
  RowSpec one = onlyStep(row, place.step);
  const TimeSlot slot = timeIn(one, {0, place.part}, role);
  if (slot.always != nullptr) return *slot.always;
  if (slot.optional != nullptr) return *slot.optional;
  if (slot.read == nullptr) return std::nullopt;
  return Duration{display_text::magnitudeOf(*slot.read)};
}

}
