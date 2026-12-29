/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_edit.h"

#include <algorithm>
#include <array>
#include <expected>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "step_access.h"
#include "trigger_sentence.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::triggerSentence;
using trigger_file::TriggerFile;

namespace {

const std::vector<std::string> kAnyItem{"??"};

enum class LineState { Any, Low, High, NoEdge };

LineState nextState(LineState now, PointerHeight height, bool withNoEdge) {
  std::array<LineState, 4> order{LineState::Any, LineState::Low, LineState::High, LineState::NoEdge};
  if (height == PointerHeight::Top) std::swap(order[1], order[2]);
  const size_t states = withNoEdge ? order.size() : order.size() - 1;
  const auto at = static_cast<size_t>(std::ranges::find(order, now) - order.begin());
  return order[(at + 1) % states];
}

EdgeKind nextKind(EdgeKind kind) {
  if (kind == EdgeKind::Rising) return EdgeKind::Falling;
  return kind == EdgeKind::Falling ? EdgeKind::Either : EdgeKind::Rising;
}

Level levelOf(LineState state) { return state == LineState::Low ? Level::Low : Level::High; }

LineState stateOf(Level level) { return level == Level::Low ? LineState::Low : LineState::High; }

bool isLimit(const LinePlace& place) { return place.role == LineRole::While || place.role == LineRole::Without; }

struct EdgePair {
  LineEdge first;
  LineEdge second;
  Width width;
};

class Planner {
 public:
  Planner(const TriggerFile& trigger, const Diagram& diagram, const i18n::Translator& translator,
          std::span<const trigger_items::Vocabulary> vocabularies)
      : trigger_(trigger), diagram_(diagram), translator_(translator), vocabularies_(vocabularies) {}

  DiagramPlan click(const DiagramHit& hit) const {
    return std::visit([&](const auto& what) { return clickOn(what); }, hit);
  }

  DiagramPlan drag(const DiagramHit& from, const DiagramHit& to) const {
    if (!isShown(from) || !isShown(to)) return notShown();
    if (const auto step = wholeStepAt(from)) return moveTo(*step, to);
    const auto* cell = std::get_if<CellHit>(&from);
    if (cell == nullptr) return notDragged();
    const DiagramCell& grabbed = cellAt(*cell);
    if (const Demand* edge = edgeIn(*cell)) return dragEdge(*cell, *edge, to);
    if (!grabbed.demands.empty() || cell->cell % 2 != 0) return notDragged();
    const auto* end = std::get_if<CellHit>(&to);
    if (end == nullptr || end->cell != cell->cell) return refused(tr("Draw between two steps, not across them"));
    return drawLine(*cell);
  }

  DiagramPlan remove(const DiagramHit& hit) const {
    if (!isShown(hit)) return notShown();
    if (const auto step = wholeStepAt(hit)) return removeWhole(*step);
    if (const auto* arrow = std::get_if<ArrowHit>(&hit)) return type(fieldOf(diagram_.arrows[arrow->arrow]), "");
    const auto* cell = std::get_if<CellHit>(&hit);
    if (cell == nullptr || cellAt(*cell).demands.empty()) return refused(tr("Nothing to remove here"));
    const LinePlace place = shownFirst(*cell).place;
    TriggerFile changed = trigger_;
    if (place.role == LineRole::Bus && std::holds_alternative<EdgeStep>(plainOf(place.step))) {
      removeValue(changed, place.step);
    } else if (place.role != LineRole::Bus && lineCanGo(trigger_.row, place)) {
      removeLine(changed, place);
    } else {
      return removeWhole(place.step.step);
    }
    return changes(std::move(changed), place.step.step);
  }

  DiagramPlan type(const TimeField& field, std::string_view text) const {
    if (field.place.step >= steps()) return notShown();
    auto typed = withTypedTime(trigger_, field, text, translator_);
    if (!typed) return refused(std::move(typed.error()), field.place.step);
    return changes(std::move(*typed), field.place.step);
  }

  DiagramPlan pickLine(size_t row, const Lane& line) const {
    if (row >= diagram_.rows.size()) return notShown();
    const std::optional<LinePlace>& missing = diagram_.rows[row].missing;
    if (!missing) return refused(tr("Line is picked already"));
    TriggerFile changed = trigger_;
    if (!setLine(changed, *missing, line)) {
      return refused(tr("Step has this line already"), missing->step.step);
    }
    return changes(std::move(changed), missing->step.step);
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  std::string wordsOf(const TriggerFile& trigger, size_t step) const {
    const std::vector<std::string> sentence = triggerSentence(trigger.row, translator_, vocabularies_);
    return step < sentence.size() ? sentence[step] : std::string();
  }

  DiagramPlan refused(std::string why, std::optional<size_t> step = std::nullopt) const {
    return {PlanResult::Refused, trigger_, step, std::nullopt, std::move(why)};
  }

  DiagramPlan onCard(size_t step) const { return refused(tr("Change this step on its card"), step); }

  DiagramPlan notDragged() const { return refused(tr("Drag edge, number of step or free place")); }

  DiagramPlan full() const { return refused(trf("Trigger has at most {} steps", kMaxSteps)); }

  DiagramPlan nothing(std::optional<size_t> step = std::nullopt, std::string text = {}) const {
    return {PlanResult::Nothing, trigger_, step, std::nullopt, std::move(text)};
  }

  DiagramPlan changes(TriggerFile changed, size_t step, std::optional<TimeField> typeNow = std::nullopt) const {
    if (changed == trigger_) return nothing(step, wordsOf(trigger_, step));
    std::string text = wordsOf(changed, step);
    return {PlanResult::Changes, std::move(changed), step, typeNow, std::move(text)};
  }

  DiagramPlan notShown() const { return nothing(); }

  bool isShown(const DiagramHit& hit) const {
    if (const auto* cell = std::get_if<CellHit>(&hit)) {
      return cell->row < diagram_.rows.size() && cell->cell < diagram_.rows[cell->row].cells.size();
    }
    if (const auto* block = std::get_if<BlockHit>(&hit)) return block->block < diagram_.blocks.size();
    if (const auto* arrow = std::get_if<ArrowHit>(&hit)) return arrow->arrow < diagram_.arrows.size();
    if (const auto* step = std::get_if<StepHit>(&hit)) return step->step < steps();
    return std::get<NoLimitHit>(hit).step < steps();
  }

  size_t steps() const { return trigger_.row.steps.size(); }
  const DiagramRow& rowOf(const CellHit& hit) const { return diagram_.rows[hit.row]; }
  const DiagramCell& cellAt(const CellHit& hit) const { return rowOf(hit).cells[hit.cell]; }
  static Lane laneOf(const DiagramRow& row) { return {*row.channel, row.name}; }
  static TimeField fieldOf(const DiagramArrow& arrow) { return {arrow.place, arrow.role}; }

  std::optional<size_t> blockAt(const CellHit& hit) const {
    for (const DiagramBlock& block : diagram_.blocks) {
      const bool its = hit.cell == gapCell(block.column) || hit.cell == columnCell(block.column);
      if (its && std::ranges::contains(block.rows, hit.row)) return block.step;
    }
    return std::nullopt;
  }

  std::optional<size_t> wholeStepAt(const DiagramHit& hit) const {
    if (const auto* step = std::get_if<StepHit>(&hit)) return step->step;
    if (const auto* block = std::get_if<BlockHit>(&hit)) return diagram_.blocks[block->block].step;
    const auto* cell = std::get_if<CellHit>(&hit);
    if (cell == nullptr) return std::nullopt;
    if (const auto step = itemsAt(*cell)) return step;
    return blockAt(*cell);
  }

  std::optional<size_t> itemsAt(const CellHit& hit) const {
    if (cellAt(hit).items.empty()) return std::nullopt;
    return cellAt(hit).demands.front().place.step.step;
  }

  StepPlace placeOf(size_t step) const {
    const auto* any = std::get_if<AnyOfStep>(&trigger_.row.steps[step].kind);
    if (any != nullptr && any->parts.size() == 1) return {step, 0};
    return {step};
  }

  const PlainStep& plainOf(const StepPlace& place) const { return *plainAt(trigger_.row, place); }

  const Demand& shownFirst(const CellHit& hit) const {
    const std::vector<Demand>& demands = cellAt(hit).demands;
    const auto own = std::ranges::find_if_not(demands, [](const Demand& demand) { return isLimit(demand.place); });
    return own != demands.end() ? *own : demands.front();
  }

  const Demand* edgeIn(const CellHit& hit) const {
    if (hit.cell % 2 == 0 || cellAt(hit).demands.empty()) return nullptr;
    const Demand& shown = shownFirst(hit);
    return isEdge(shown.shape) ? &shown : nullptr;
  }

  LineFact factAt(const LinePlace& place) const { return linesAt(trigger_.row, place.step, place.role)[place.index]; }

  DiagramPlan clickOn(const StepHit& hit) const {
    if (!isShown(hit)) return notShown();
    return nothing(hit.step, wordsOf(trigger_, hit.step));
  }

  DiagramPlan clickOn(const BlockHit& hit) const {
    if (!isShown(hit)) return notShown();
    return onCard(diagram_.blocks[hit.block].step);
  }

  DiagramPlan clickOn(const ArrowHit& hit) const {
    if (!isShown(hit)) return notShown();
    return asksFor(fieldOf(diagram_.arrows[hit.arrow]));
  }

  DiagramPlan clickOn(const NoLimitHit& hit) const {
    if (!isShown(hit)) return notShown();
    return asksFor({{hit.step}, TimeRole::Within});
  }

  DiagramPlan asksFor(const TimeField& field) const {
    DiagramPlan plan = nothing(field.place.step, wordsOf(trigger_, field.place.step));
    plan.typeNow = field;
    return plan;
  }

  DiagramPlan clickOn(const CellHit& hit) const {
    if (!isShown(hit)) return notShown();
    if (const auto step = blockAt(hit)) return onCard(*step);
    if (const auto step = itemsAt(hit)) return nothing(*step, wordsOf(trigger_, *step));
    if (const Demand* edge = edgeIn(hit)) return turnEdge(edge->place);
    if (cellAt(hit).demands.empty()) return clickFree(hit);
    const LinePlace place = shownFirst(hit).place;
    if (isLimit(place)) return nextWhile(hit, place.step.step);
    if (std::holds_alternative<IntervalStep>(plainOf(place.step))) return turnEdge(place);
    return takesLevels(place) ? nextLevelAtStep(hit, place.step) : onCard(place.step.step);
  }

  DiagramPlan turnEdge(const LinePlace& place) const {
    const LineFact fact = factAt(place);
    TriggerFile changed = trigger_;
    if (fact.edge) {
      setEdge(changed, place, nextKind(*fact.edge));
    } else if (fact.level) {
      setLevel(changed, place, *fact.level == Level::Low ? Level::High : Level::Low);
    } else {
      return onCard(place.step.step);
    }
    return changes(std::move(changed), place.step.step);
  }

  std::optional<std::string> noLineIn(const DiagramRow& row) const {
    if (row.channel) return std::nullopt;
    return row.missing ? tr("Pick line first") : tr("Value of bus is set on card of step");
  }

  DiagramPlan clickFree(const CellHit& hit) const {
    if (rowOf(hit).decoder) return addThere(hit, StepKind::Decoded);
    if (auto why = noLineIn(rowOf(hit))) return refused(std::move(*why));
    const size_t column = hit.cell / 2;
    const bool onLevel = hit.height != PointerHeight::Middle;
    if (hit.cell % 2 != 0) {
      const size_t step = diagram_.columns[column].step;
      if (!onLevel) return refused(trf("Click left or right of step {0}", step + 1));
      if (readsLevelsAt(column)) return nextLevelAtStep(hit, placeOf(step));
      return nextWhile(hit, step);
    }
    if (onLevel) {
      const bool between = column > 0 && column < diagram_.columns.size();
      if (!between) return refused(tr("Levels are drawn between two steps"));
      return nextWhile(hit, diagram_.columns[column].step);
    }
    return addThere(hit, StepKind::Edge);
  }

  bool readsLevelsAt(size_t column) const {
    const DiagramColumn& there = diagram_.columns[column];
    const PlainStep* plain = plainAt(trigger_.row, placeOf(there.step));
    if (plain == nullptr) return false;
    if (const auto* pattern = std::get_if<PatternStep>(plain)) return pattern->rule == PatternRule::Is;
    const auto* edge = std::get_if<EdgeStep>(plain);
    if (edge == nullptr) return false;
    return there.kind == (edge->readAtPicoseconds < 0 ? ColumnKind::Begin : ColumnKind::Step);
  }

  bool takesLevels(const LinePlace& place) const {
    const auto* pattern = std::get_if<PatternStep>(&plainOf(place.step));
    return place.role == LineRole::AtEdge ||
           (place.role == LineRole::Main && pattern != nullptr && pattern->rule == PatternRule::Is);
  }

  std::optional<size_t> indexOf(const TriggerFile& trigger, const StepPlace& place, LineRole role,
                                LineId line) const {
    const std::vector<LineFact> facts = linesAt(trigger.row, place, role);
    const auto found = std::ranges::find(facts, line, &LineFact::line);
    if (line == kNoLine || found == facts.end()) return std::nullopt;
    return static_cast<size_t>(found - facts.begin());
  }

  DiagramPlan nextLevelAtStep(const CellHit& hit, const StepPlace& place) const {
    const DiagramRow& row = rowOf(hit);
    if (auto why = noLineIn(row)) return refused(std::move(*why), place.step);
    const LineRole role = std::holds_alternative<EdgeStep>(plainOf(place)) ? LineRole::AtEdge : LineRole::Main;
    const auto index = indexOf(trigger_, place, role, row.line);
    const LineState now = index ? stateOf(*linesAt(trigger_.row, place, role)[*index].level) : LineState::Any;
    constexpr bool withNoEdge = false;
    LineState next = nextState(now, hit.height, withNoEdge);
    TriggerFile changed = trigger_;
    if (!index) {
      addLine(changed, place, role, laneOf(row));
      const size_t added = linesAt(changed.row, place, role).size() - 1;
      setLevel(changed, {place, role, added}, levelOf(next));
    } else if (next == LineState::Any && lineCanGo(trigger_.row, {place, role, *index})) {
      removeLine(changed, {place, role, *index});
    } else {
      if (next == LineState::Any) next = nextState(next, hit.height, withNoEdge);
      setLevel(changed, {place, role, *index}, levelOf(next));
    }
    return changes(std::move(changed), place.step);
  }

  DiagramPlan nextWhile(const CellHit& hit, size_t step) const {
    const DiagramRow& row = rowOf(hit);
    if (auto why = noLineIn(row)) return refused(std::move(*why), step);
    const StepPlace place{step};
    LineState now = LineState::Any;
    if (const auto index = indexOf(trigger_, place, LineRole::While, row.line)) {
      now = stateOf(trigger_.row.steps[step].during[*index].level);
    }
    if (indexOf(trigger_, place, LineRole::Without, row.line)) now = LineState::NoEdge;
    TriggerFile changed = trigger_;
    for (const LineRole role : {LineRole::While, LineRole::Without}) {
      while (const auto index = indexOf(changed, place, role, row.line)) removeLine(changed, {place, role, *index});
    }
    constexpr bool withNoEdge = true;
    const LineState next = nextState(now, hit.height, withNoEdge);
    if (next == LineState::NoEdge) {
      addLine(changed, place, LineRole::Without, laneOf(row));
      setEdge(changed, {place, LineRole::Without, changed.row.steps[step].without.size() - 1}, EdgeKind::Either);
    } else if (next != LineState::Any) {
      addLine(changed, place, LineRole::While, laneOf(row));
      setLevel(changed, {place, LineRole::While, changed.row.steps[step].during.size() - 1}, levelOf(next));
    }
    return changes(std::move(changed), step);
  }

  bool isInside(size_t gap) const {
    if (gap == 0 || gap >= diagram_.columns.size()) return false;
    const DiagramColumn& left = diagram_.columns[gap - 1];
    return left.kind != ColumnKind::Run && left.kind != ColumnKind::Step;
  }

  size_t stepRightOf(size_t gap) const { return gap < diagram_.columns.size() ? diagram_.columns[gap].step : steps(); }

  DiagramPlan addThere(const CellHit& hit, StepKind kind) const {
    const size_t gap = hit.cell / 2;
    const size_t step = stepRightOf(gap);
    if (isInside(gap)) return refused(trf("Step {0} is measured here: draw left or right of it", step + 1), step);
    if (steps() >= kMaxSteps) return full();
    TriggerFile changed = trigger_;
    if (kind == StepKind::Decoded) {
      insertStep(changed, step, kind);
      std::get<PlainStep>(changed.row.steps[step].kind) =
          DecodedStep{rowOf(hit).decoder->decoder, {.row = rowOf(hit).decoder->row, .wanted = kAnyItem}};
    } else {
      insertStep(changed, step, kind, laneOf(rowOf(hit)));
    }
    std::optional<TimeField> typeNow;
    if (kind == StepKind::Quiet) typeNow = TimeField{{step}, TimeRole::Main};
    if (kind == StepKind::Pulse) {
      typeNow = TimeField{{step}, TimeRole::WidthLow};
      setLevel(changed, {{step}, LineRole::Main, 0}, hit.height == PointerHeight::Top ? Level::High : Level::Low);
    }
    return changes(std::move(changed), step, typeNow);
  }

  DiagramPlan drawLine(const CellHit& hit) const {
    if (rowOf(hit).decoder) return clickFree(hit);
    if (auto why = noLineIn(rowOf(hit))) return refused(std::move(*why));
    return addThere(hit, hit.height == PointerHeight::Middle ? StepKind::Quiet : StepKind::Pulse);
  }

  DiagramPlan removeWhole(size_t step) const {
    TriggerFile changed = trigger_;
    removeStep(changed, step);
    const size_t left = changed.row.steps.size();
    std::optional<size_t> selected;
    if (left > 0) selected = (std::min)(step, left - 1);
    return {PlanResult::Changes, std::move(changed), selected, std::nullopt, trf("Remove step {0}", step + 1)};
  }

  std::optional<size_t> placeBetweenSteps(size_t dragged, const DiagramHit& to) const {
    const auto besides = [&](size_t step) { return step > dragged ? step + 1 : step; };
    if (const auto* step = std::get_if<StepHit>(&to)) return besides(step->step);
    if (const auto* block = std::get_if<BlockHit>(&to)) return besides(diagram_.blocks[block->block].step);
    const auto* cell = std::get_if<CellHit>(&to);
    if (cell == nullptr) return std::nullopt;
    const size_t column = cell->cell / 2;
    const size_t step = stepRightOf(column);
    return cell->cell % 2 != 0 || isInside(column) ? besides(step) : step;
  }

  bool isOwnPlace(size_t step, const DiagramHit& to) const {
    if (const auto* number = std::get_if<StepHit>(&to)) return number->step == step;
    const auto* cell = std::get_if<CellHit>(&to);
    if (cell == nullptr || stepRightOf(cell->cell / 2) != step) return false;
    return cell->cell % 2 != 0 || isInside(cell->cell / 2);
  }

  DiagramPlan noPlace() const { return refused(tr("Drop it left or right of other step")); }

  DiagramPlan moveTo(size_t step, const DiagramHit& to) const {
    const auto before = placeBetweenSteps(step, to);
    if (!before) return noPlace();
    const size_t place = *before > step ? *before - 1 : *before;
    if (place == step) return nothing(step);
    TriggerFile changed = trigger_;
    moveStep(changed, step, place);
    if (changed == trigger_) return nothing(place);
    return {PlanResult::Changes, std::move(changed), place, std::nullopt,
            trf("Move step {0} to place {1}", step + 1, place + 1)};
  }

  DiagramPlan dragEdge(const CellHit& from, const Demand& edge, const DiagramHit& to) const {
    const size_t step = edge.place.step.step;
    if (const auto pair = pairIn(plainOf(edge.place.step))) {
      return pullApart(step, *pair, diagram_.columns[from.cell / 2].kind != ColumnKind::Step, to);
    }
    const auto* edges = std::get_if<EdgeStep>(&plainOf(edge.place.step));
    if (edges == nullptr) return moveTo(step, to);
    if (edges->edges.size() > 1) return takeOut(edge.place, to);
    if (const auto other = neighborEdgeAt(from, step, to)) return join((std::min)(step, *other));
    return moveTo(step, to);
  }

  static std::optional<EdgePair> pairIn(const PlainStep& plain) {
    if (const auto* pulse = std::get_if<PulseStep>(&plain)) {
      const bool low = pulse->level == Level::Low;
      return EdgePair{{pulse->line, low ? EdgeKind::Falling : EdgeKind::Rising},
                      {pulse->line, low ? EdgeKind::Rising : EdgeKind::Falling},
                      pulse->width};
    }
    const auto* interval = std::get_if<IntervalStep>(&plain);
    if (interval == nullptr || interval->width.rule == WidthRule::Longer) return std::nullopt;
    return EdgePair{interval->edge, interval->edge, interval->width};
  }

  static Step edgeStep(const LineEdge& edge) {
    EdgeStep only;
    only.edges = {edge};
    Step step;
    step.kind = PlainStep{std::move(only)};
    return step;
  }

  DiagramPlan pullApart(size_t step, const EdgePair& pair, bool firstIsDragged, const DiagramHit& to) const {
    if (isOwnPlace(step, to)) return nothing(step);
    const auto before = placeBetweenSteps(step, to);
    if (!before) return noPlace();
    if (steps() >= kMaxSteps) return full();
    const bool dropsBefore = *before <= step;
    Step stays = trigger_.row.steps[step];
    Step dragged = edgeStep(firstIsDragged ? pair.first : pair.second);
    stays.kind = edgeStep(firstIsDragged ? pair.second : pair.first).kind;
    const bool besides = dropsBefore ? *before == step : *before == step + 1;
    if (besides && dropsBefore == firstIsDragged) {
      dragged.during = stays.during;
      dragged.without = stays.without;
      Step& first = firstIsDragged ? dragged : stays;
      Step& second = firstIsDragged ? stays : dragged;
      first.atLeast = trigger_.row.steps[step].atLeast;
      first.atMost = trigger_.row.steps[step].atMost;
      const bool between = pair.width.rule == WidthRule::Between;
      second.atLeast = between ? std::optional(pair.width.low) : std::nullopt;
      second.atMost = between ? pair.width.high : pair.width.low;
    }
    TriggerFile changed = trigger_;
    std::vector<Step>& all = changed.row.steps;
    all[step] = std::move(stays);
    all.insert(all.begin() + static_cast<std::ptrdiff_t>(*before), std::move(dragged));
    return changes(std::move(changed), *before);
  }

  DiagramPlan takeOut(const LinePlace& place, const DiagramHit& to) const {
    const size_t step = place.step.step;
    if (isOwnPlace(step, to)) return nothing(step);
    const auto before = placeBetweenSteps(step, to);
    if (!before) return noPlace();
    if (steps() >= kMaxSteps) return full();
    const LineFact fact = factAt(place);
    TriggerFile changed = trigger_;
    removeLine(changed, place);
    std::vector<Step>& all = changed.row.steps;
    all.insert(all.begin() + static_cast<std::ptrdiff_t>(*before), edgeStep({fact.line, *fact.edge}));
    return changes(std::move(changed), *before);
  }

  std::optional<size_t> neighborEdgeAt(const CellHit& from, size_t step, const DiagramHit& to) const {
    const auto* cell = std::get_if<CellHit>(&to);
    if (cell == nullptr || cell->row != from.row) return std::nullopt;
    const Demand* edge = edgeIn(*cell);
    if (edge == nullptr) return std::nullopt;
    const size_t other = edge->place.step.step;
    const auto* edges = std::get_if<EdgeStep>(&plainOf(edge->place.step));
    if (other == step || (other + 1 != step && step + 1 != other) || edges == nullptr) return std::nullopt;
    return edges->edges.size() == 1 ? std::optional(other) : std::nullopt;
  }

  DiagramPlan join(size_t first) const {
    const Step& one = trigger_.row.steps[first];
    const Step& other = trigger_.row.steps[first + 1];
    const auto& left = std::get<EdgeStep>(plainOf(placeOf(first)));
    const auto& right = std::get<EdgeStep>(plainOf(placeOf(first + 1)));
    for (const EdgeStep* edge : {&left, &right}) {
      if (edge->other != Pattern{} || edge->readAtPicoseconds != 0) return onCard(edge == &left ? first : first + 1);
    }
    const EdgeKind begin = left.edges[0].kind;
    const EdgeKind end = right.edges[0].kind;
    if (begin != end && (begin == EdgeKind::Either || end == EdgeKind::Either)) {
      return refused(tr("Pulse needs one rising and one falling edge"), first);
    }
    if (one.during != other.during || one.without != other.without) {
      return refused(tr("Take levels between these edges away first"), first + 1);
    }
    if (other.atLeast && !other.atMost) {
      return refused(tr("Take shortest time between these edges away first"), first + 1);
    }
    TriggerFile changed = trigger_;
    removeStep(changed, first + 1);
    const StepPlace place{first};
    setKind(changed, place, begin == end ? StepKind::Interval : StepKind::Pulse);
    std::optional<TimeField> typeNow;
    setWidthRule(changed, place, other.atLeast ? WidthRule::Between : WidthRule::Shorter);
    if (other.atMost) {
      setTime(changed, place, TimeRole::WidthHigh, other.atMost);
      setTime(changed, place, TimeRole::WidthLow, other.atLeast ? other.atLeast : other.atMost);
    } else {
      typeNow = TimeField{place, TimeRole::WidthLow};
    }
    return changes(std::move(changed), first, typeNow);
  }

  const TriggerFile& trigger_;
  const Diagram& diagram_;
  const i18n::Translator& translator_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
};

}

DiagramPlan DiagramEditor::click(const DiagramHit& hit) const {
  return Planner(trigger_, diagram_, translator_, vocabularies_).click(hit);
}

DiagramPlan DiagramEditor::drag(const DiagramHit& from, const DiagramHit& to) const {
  return Planner(trigger_, diagram_, translator_, vocabularies_).drag(from, to);
}

DiagramPlan DiagramEditor::remove(const DiagramHit& hit) const {
  return Planner(trigger_, diagram_, translator_, vocabularies_).remove(hit);
}

DiagramPlan DiagramEditor::type(const TimeField& field, std::string_view text) const {
  return Planner(trigger_, diagram_, translator_, vocabularies_).type(field, text);
}

DiagramPlan DiagramEditor::pickLine(size_t row, const Lane& line) const {
  return Planner(trigger_, diagram_, translator_, vocabularies_).pickLine(row, line);
}

}
