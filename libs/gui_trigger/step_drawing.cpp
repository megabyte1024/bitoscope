/*
 * SPDX-License-Identifier: MIT
 */

#include "step_drawing.h"

#include <utility>
#include <variant>

#include "value_choice.h"
#include "magnitude.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::valueChoice;

namespace {

DrawnTime exactly(TimeRole role, Duration time) { return {role, std::nullopt, ArrowRule::Exactly, time, {}}; }

class PlainDrawing {
 public:
  explicit PlainDrawing(StepPlace place) { drawing_.place = place; }

  StepDrawing take() { return std::move(drawing_); }

  void operator()(const EdgeStep& step) {
    const bool onSameSample = step.allWithin && step.allWithin->picoseconds == 0;
    if (step.edges.size() > 1 && !onSameSample) drawing_.exact = false;
    const bool readsLater = step.readAtPicoseconds > 0;
    const bool readsBefore = step.readAtPicoseconds < 0;
    for (size_t i = 0; i < step.edges.size(); ++i) {
      Stroke& edge = stroke(step.edges[i].line, LineRole::Main, i);
      (readsLater ? edge.begin : edge.end) = edgeShape(step.edges[i].kind);
    }
    for (Stroke& held : patternStrokes(step.other, LineRole::AtEdge)) {
      std::swap(readsBefore ? held.begin : held.end, held.between);
      drawing_.strokes.push_back(std::move(held));
    }
    if (!readsLater && !readsBefore) return;
    drawing_.beginning = StepBeginning::DrawnThere;
    drawing_.time = exactly(TimeRole::Read, {display_text::magnitudeOf(step.readAtPicoseconds)});
  }

  void operator()(const PulseStep& step) {
    Stroke held;
    held.lines = {step.line};
    held.place = {drawing_.place, LineRole::Main, 0};
    held.between = levelShape(step.level);
    lasting({std::move(held)}, step.width);
  }

  void operator()(const IntervalStep& step) {
    Stroke& edge = stroke(step.edge.line, LineRole::Main, 0);
    edge.between = withoutEdge(step.edge.kind);
    if (step.width.rule == WidthRule::Longer) {
      edge.end = edge.between;
      drawing_.beginning = StepBeginning::EarliestPossible;
    } else {
      edge.begin = edge.end = edgeShape(step.edge.kind);
      drawing_.beginning = StepBeginning::DrawnThere;
    }
    width(step.width);
  }

  void operator()(const QuietStep& step) {
    for (size_t i = 0; i < step.lines.size(); ++i) {
      Stroke& line = stroke(step.lines[i], LineRole::Main, i);
      line.between = line.end = Shape::NoEdge;
    }
    drawing_.beginning = StepBeginning::EarliestPossible;
    drawing_.time = exactly(TimeRole::Main, step.time);
  }

  void operator()(const PatternStep& step) {
    std::vector<Stroke> held = patternStrokes(step.pattern, LineRole::Main);
    switch (step.rule) {
      case PatternRule::Is:
        for (Stroke& one : held) std::swap(one.end, one.between);
        drawing_.strokes = std::move(held);
        return;
      case PatternRule::Entered:
      case PatternRule::Left:
        if (held.size() != 1) drawing_.exact = false;
        for (Stroke& one : held) {
          const Level pattern = std::exchange(one.between, Shape::Any) == Shape::Low ? Level::Low : Level::High;
          one.end = step.rule == PatternRule::Entered ? edgeInto(pattern) : edgeOutOf(pattern);
        }
        drawing_.strokes = std::move(held);
        return;
      case PatternRule::Lasts:
        staying(std::move(held));
        drawing_.time = exactly(TimeRole::Main, step.time);
        return;
      case PatternRule::Lasted:
        lasting(std::move(held), step.width);
        return;
    }
  }

  void operator()(const EdgeCountStep& step) {
    const bool endsAtEdge = step.rule == CountRule::Number || step.rule == CountRule::More;
    if (std::holds_alternative<AfterPause>(step.counted) || step.rule == CountRule::Outside) drawing_.exact = false;
    Stroke& counted = stroke(step.edge.line, LineRole::Main, 0);
    counted.count = CountedEdges{step.edge.kind, step.rule, step.low, step.rule == CountRule::Between ? step.high : 0};
    if (endsAtEdge) counted.end = edgeShape(step.edge.kind);
    if (std::holds_alternative<AfterStepBefore>(step.counted)) drawing_.measuresFromStepBefore = true;
    if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      Stroke& bound = stroke(between->edge.line, LineRole::Counted, 0);
      bound.begin = edgeShape(between->edge.kind);
      bound.between = withoutEdge(between->edge.kind);
      if (!endsAtEdge) bound.end = bound.begin;
      drawing_.beginning = StepBeginning::DrawnThere;
    }
    if (const auto* lasting = std::get_if<WhileLevel>(&step.counted)) {
      const Level level = lasting->level.level;
      Stroke& pulse = stroke(lasting->level.line, LineRole::Counted, 0);
      pulse.between = levelShape(level);
      pulse.begin = endsAtEdge ? pulse.between : edgeInto(level);
      pulse.end = endsAtEdge ? levelBefore(level) : edgeOutOf(level);
      drawing_.beginning = endsAtEdge ? StepBeginning::EarliestPossible : StepBeginning::DrawnThere;
    }
  }

  void operator()(const SetupHoldStep& step) {
    const bool setup = step.setup.picoseconds != 0;
    const bool hold = step.hold.picoseconds != 0;
    if (step.data.size() != 1 || (setup && hold)) drawing_.exact = false;
    Shape Stroke::* const clockAt = hold ? &Stroke::begin : &Stroke::end;
    Shape Stroke::* const dataAt = hold ? &Stroke::end : &Stroke::begin;
    stroke(step.clock.line, LineRole::Main, 0).*clockAt = edgeShape(step.clock.kind);
    for (size_t i = 0; i < step.data.size(); ++i) stroke(step.data[i], LineRole::Data, i).*dataAt = Shape::Either;
    drawing_.beginning = StepBeginning::DrawnThere;
    drawing_.endMayBeBeginning = true;
    drawing_.time = DrawnTime{hold ? TimeRole::Hold : TimeRole::Setup, std::nullopt, ArrowRule::Shorter,
                              hold ? step.hold : step.setup, {}};
  }

  void operator()(const WaitStep& step) {
    drawing_.measuresFromStepBefore = true;
    drawing_.time = exactly(TimeRole::Main, step.time);
  }

  void operator()(const DecodedStep& step) {
    Stroke& items = drawing_.strokes.emplace_back();
    items.place = {drawing_.place, LineRole::Decoder, 0};
    items.decoder = DecoderRow{step.decoder, step.items.row};
    drawing_.measuresFromStepBefore = step.items.number != 0;
  }

 private:
  Stroke& stroke(LineId line, LineRole role, size_t index) {
    Stroke& added = drawing_.strokes.emplace_back();
    added.lines = {line};
    added.place = {drawing_.place, role, index};
    return added;
  }

  std::vector<Stroke> patternStrokes(const Pattern& pattern, LineRole role) const {
    std::vector<Stroke> strokes;
    for (size_t i = 0; i < pattern.levels.size(); ++i) {
      Stroke& held = strokes.emplace_back();
      held.lines = {pattern.levels[i].line};
      held.place = {drawing_.place, role, i};
      held.between = levelShape(pattern.levels[i].level);
    }
    if (pattern.value) {
      Stroke& held = strokes.emplace_back();
      held.lines = pattern.value->lines;
      held.place = {drawing_.place, LineRole::Bus, 0};
      held.between = Shape::High;
      held.value = valueChoice(*pattern.value);
    }
    return strokes;
  }

  void staying(std::vector<Stroke> held) {
    for (Stroke& one : held) one.begin = one.end = one.between;
    drawing_.beginning = StepBeginning::EarliestPossible;
    drawing_.strokes = std::move(held);
  }

  void lasting(std::vector<Stroke> held, const Width& limits) {
    if (limits.rule == WidthRule::Longer) {
      staying(std::move(held));
    } else {
      if (held.size() != 1) drawing_.exact = false;
      for (Stroke& one : held) {
        const Level level = one.between == Shape::Low ? Level::Low : Level::High;
        one.begin = edgeInto(level);
        one.end = edgeOutOf(level);
      }
      drawing_.beginning = StepBeginning::DrawnThere;
      drawing_.strokes = std::move(held);
    }
    width(limits);
  }

  void width(const Width& limits) {
    switch (limits.rule) {
      case WidthRule::Shorter:
        drawing_.time = DrawnTime{TimeRole::WidthLow, std::nullopt, ArrowRule::Shorter, limits.low, {}};
        return;
      case WidthRule::Longer:
        drawing_.time = DrawnTime{TimeRole::WidthLow, std::nullopt, ArrowRule::Longer, limits.low, {}};
        return;
      case WidthRule::Between:
        drawing_.time =
            DrawnTime{TimeRole::WidthLow, TimeRole::WidthHigh, ArrowRule::Between, limits.low, limits.high};
        return;
      case WidthRule::Outside:
        drawing_.exact = false;
        return;
    }
  }

  StepDrawing drawing_;
};

StepDrawing plainDrawing(const PlainStep& plain, StepPlace place) {
  PlainDrawing drawing(place);
  std::visit(drawing, plain);
  StepDrawing drawn = drawing.take();
  if (drawn.strokes.empty() && !std::holds_alternative<WaitStep>(plain)) drawn.exact = false;
  return drawn;
}

}

StepDrawing drawingOf(const RowSpec& row, size_t step) {
  const auto& kind = row.steps[step].kind;
  if (const auto* plain = std::get_if<PlainStep>(&kind)) return plainDrawing(*plain, {step});
  const auto& parts = std::get<AnyOfStep>(kind).parts;
  if (parts.size() == 1) return plainDrawing(parts[0], {step, 0});
  StepDrawing any;
  any.exact = false;
  any.place = {step};
  for (size_t i = 0; i < parts.size(); ++i) {
    for (Stroke& stroke : plainDrawing(parts[i], {step, i}).strokes) any.strokes.push_back(std::move(stroke));
  }
  return any;
}

std::vector<Stroke> whileAndWithout(const Step& step, size_t number) {
  std::vector<Stroke> strokes;
  const auto add = [&](LineId line, LineRole role, size_t index, Shape shape) {
    Stroke& stroke = strokes.emplace_back();
    stroke.lines = {line};
    stroke.place = {{number}, role, index};
    stroke.begin = stroke.between = stroke.end = shape;
  };
  for (size_t i = 0; i < step.during.size(); ++i) {
    add(step.during[i].line, LineRole::While, i, levelShape(step.during[i].level));
  }
  for (size_t i = 0; i < step.without.size(); ++i) {
    add(step.without[i].line, LineRole::Without, i, withoutEdge(step.without[i].kind));
  }
  return strokes;
}

std::optional<DrawnTime> limitOf(const Step& step) {
  if (step.atLeast && step.atMost) {
    return DrawnTime{TimeRole::NotBefore, TimeRole::Within, ArrowRule::Between, *step.atLeast, *step.atMost};
  }
  if (step.atLeast) return DrawnTime{TimeRole::NotBefore, std::nullopt, ArrowRule::AtLeast, *step.atLeast, {}};
  if (step.atMost) return DrawnTime{TimeRole::Within, std::nullopt, ArrowRule::AtMost, *step.atMost, {}};
  return std::nullopt;
}

}
