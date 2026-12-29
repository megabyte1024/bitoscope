/*
 * SPDX-License-Identifier: MIT
 */

#include "step_ways.h"

#include <algorithm>
#include <utility>

#include "each_kind.h"

namespace bitoscope::trigger_row {

using words::kNoLimit;
using words::Limits;
using words::OutWords;
using words::Word;
using words::Words;

namespace {

OutWords partOf(BlockWords& words, const Block& block) { return std::span(words).first(block.words()); }

Words noneOf(const Block& block) { return Words(words::kNoWords).first(block.words()); }

Limits laterThan(uint64_t distance, Limits limits) { return {(std::max)(distance, limits.least), limits.most}; }

Limits oneSampleBefore(Limits limits) {
  return {limits.least - 1, limits.most == kNoLimit ? kNoLimit : limits.most - 1};
}

}

MomentWay::MomentWay(Source source, Limits limits, bool completesAtRun)
    : source_(std::move(source)),
      later_(limits.least, limits.most),
      completesAtRun_(completesAtRun),
      completesAtEveryEvent_(completesAtRun && limits.most == kNoLimit) {}

std::optional<ConditionId> MomentWay::everyEvent() const {
  const Plain* plain = std::get_if<Plain>(&source_);
  if (!plain || !completesAtEveryEvent_) return std::nullopt;
  return plain->events;
}

void MomentWay::step(Block& block, OutWords out) {
  BlockWords scratch;
  const OutWords found = partOf(scratch, block);
  const auto wordsOf = [&](ConditionId id) { return block.conditions.words(id); };
  const auto readBeside = [&](words::QuietStep& delay, ConditionId delayed, ConditionId other) {
    delay.step(wordsOf(delayed), noneOf(block), found);
    const Words beside = wordsOf(other);
    for (size_t i = 0; i < found.size(); ++i) found[i] &= beside[i];
    return Words(found);
  };
  const Words events =
      std::visit(Overloaded{[&](Plain& source) { return wordsOf(source.events); },
                            [&](EdgeReadLater& later) { return readBeside(later.delay, later.edges, later.read); },
                            [&](EdgeReadEarlier& early) { return readBeside(early.delay, early.read, early.edges); },
                            [&](FirstEdgeAfterPause& source) {
                              BlockWords over;
                              source.pauses.step(wordsOf(source.edges), block.base, found, partOf(over, block));
                              return Words(found);
                            }},
                 source_);
  BlockWords unbroken;
  for (size_t i = 0; i < block.words(); ++i) unbroken[i] = events[i] & ~block.broken[i];
  later_.step(block.previous, partOf(unbroken, block), block.broken, out);
  if (completesAtRun_) out[0] |= unbroken[0] & words::atRun(block.base);
}

bool MomentWay::open() const { return std::holds_alternative<FirstEdgeAfterPause>(source_) || later_.open(); }

size_t MomentWay::keptBytes() const {
  const size_t inSource =
      std::visit(Overloaded{[](const Plain&) { return size_t{0}; },
                            [](const EdgeReadLater& source) { return source.delay.keptBytes(); },
                            [](const EdgeReadEarlier& source) { return source.delay.keptBytes(); },
                            [](const FirstEdgeAfterPause&) { return size_t{0}; }},
                 source_);
  return inSource + later_.keptBytes();
}

MeasuredWay::MeasuredWay(Measure measure) : measure_(std::move(measure)) {}

void MeasuredWay::step(Block& block, OutWords out) {
  std::visit(Overloaded{[&](Quiet& quiet) {
                          quiet.step.step(block.previous, block.conditions.words(quiet.changes), block.broken, out);
                        },
                        [&](Held& held) {
                          held.step.step(block.previous, block.conditions.words(held.holds), block.broken, out);
                        },
                        [&](Wait& wait) { wait.step.step(block.previous, block.broken, out); }},
             measure_);
}

bool MeasuredWay::open() const {
  return std::visit([](const auto& measure) { return measure.step.open(); }, measure_);
}

size_t MeasuredWay::keptBytes() const {
  return std::visit([](const auto& measure) { return measure.step.keptBytes(); }, measure_);
}

SpanWay::SpanWay(Bounds bounds, ConditionId edges, std::vector<Measure> measures, Limits limits)
    : bounds_(std::move(bounds)),
      edges_(edges),
      measures_(std::move(measures)),
      begun_(1, oneSampleBefore(limits)) {}

void SpanWay::step(Block& block, OutWords out) {
  const Words edges = block.conditions.words(edges_);
  BlockWords firstEdges;
  BlockWords pausesOver;
  Words begins;
  Words ends;
  if (auto* pauses = std::get_if<words::Pauses>(&bounds_)) {
    pauses->step(edges, block.base, partOf(firstEdges, block), partOf(pausesOver, block));
    begins = partOf(firstEdges, block);
    ends = partOf(pausesOver, block);
  } else {
    begins = block.conditions.words(std::get<Between>(bounds_).begins);
    ends = block.conditions.words(std::get<Between>(bounds_).ends);
  }
  std::ranges::fill(out, 0);
  for (Measure& measure : measures_) {
    BlockWords scratch;
    const OutWords found = partOf(scratch, block);
    std::visit(Overloaded{[&](Length& length) {
                            length.inside.step(begins, ends, length.endCloses ? ends : noneOf(block), found);
                          },
                          [&](auto& count) { count.counted.step(begins, edges, ends, found); }},
               measure);
    for (size_t i = 0; i < out.size(); ++i) out[i] |= found[i];
  }
  BlockWords scratch;
  const OutWords begun = partOf(scratch, block);
  begun_.step(block.previous, {&begins, 1}, block.broken, begun);
  for (size_t i = 0; i < out.size(); ++i) {
    out[i] &= ((begun[i] << 1) | begunBefore_) & ~block.broken[i];
    begunBefore_ = begun[i] >> 63;
  }
}

bool SpanWay::open() const {
  const bool mayEndOnNextSample = begunBefore_ != 0;
  return std::holds_alternative<words::Pauses>(bounds_) || begun_.open() || mayEndOnNextSample;
}

size_t SpanWay::keptBytes() const {
  size_t bytes = begun_.keptBytes();
  for (const Measure& measure : measures_) {
    bytes += std::visit(Overloaded{[](const Length& length) { return length.inside.keptBytes(); },
                                   [](const auto& count) { return count.counted.keptBytes(); }},
                        measure);
  }
  return bytes;
}

CountFromStartWay::CountFromStartWay(ConditionId edges, std::optional<Level> level, uint64_t number, Limits limits)
    : edges_(edges), level_(level), counted_(number, limits) {}

void CountFromStartWay::step(Block& block, OutWords out) {
  const Words edges = block.conditions.words(edges_);
  if (!level_) {
    counted_.step(block.previous, edges, block.broken, out);
  } else {
    const Words holds = block.conditions.words(level_->holds);
    const Words ends = block.conditions.words(level_->ends);
    BlockWords starts;
    BlockWords over;
    for (size_t i = 0; i < out.size(); ++i) {
      starts[i] = block.previous[i] & holds[i];
      over[i] = ends[i] | block.broken[i];
    }
    counted_.step(partOf(starts, block), edges, partOf(over, block), out);
  }
  for (size_t i = 0; i < out.size(); ++i) out[i] &= ~block.broken[i];
}

TogetherWay::TogetherWay(std::vector<ConditionId> edges, uint64_t withinSamples, std::optional<ConditionId> read,
                         int64_t readAtSamples, Limits limits)
    : edges_(std::move(edges)),
      read_(read),
      readsLater_(readAtSamples > 0),
      together_(edges_.size(), withinSamples),
      seen_(edges_.size(), limits),
      edgeWords_(edges_.size()),
      earlier_(readsLater_ ? 0 : static_cast<uint64_t>(-readAtSamples)),
      later_(readsLater_ ? static_cast<uint64_t>(readAtSamples) : 0) {}

void TogetherWay::step(Block& block, OutWords out) {
  for (size_t line = 0; line < edges_.size(); ++line) edgeWords_[line] = block.conditions.words(edges_[line]);
  together_.step(edgeWords_, out);
  keepSeenSinceStart(block, out);
  if (!read_) return;
  const Words read = block.conditions.words(*read_);
  BlockWords scratch;
  const OutWords delayed = partOf(scratch, block);
  if (readsLater_) {
    later_.step(out, block.broken, delayed);
    for (size_t i = 0; i < out.size(); ++i) out[i] = delayed[i] & read[i];
  } else {
    earlier_.step(read, noneOf(block), delayed);
    for (size_t i = 0; i < out.size(); ++i) out[i] &= delayed[i];
  }
}

void TogetherWay::keepSeenSinceStart(const Block& block, OutWords candidates) {
  BlockWords scratch;
  const OutWords seen = partOf(scratch, block);
  seen_.step(block.previous, edgeWords_, block.broken, seen);
  for (size_t i = 0; i < candidates.size(); ++i) candidates[i] &= seen[i];
}

namespace {

class WaysOf {
 public:
  WaysOf(const BoundStep& step, bool isFirst, BlockConditions& conditions, ItemLanes& lanes)
      : limits_{(std::max)(step.minSamples.value_or(1), uint64_t{1}), step.maxSamples.value_or(kNoLimit)},
        completesAtRun_(isFirst && !step.minSamples),
        conditions_(conditions),
        lanes_(lanes) {}

  StepWays ways() && { return {std::move(ways_), std::move(decoded_)}; }

  void operator()(const BoundEdgeStep& step) {
    const bool readsLater = step.readAtSamples > 0;
    const auto distance = static_cast<uint64_t>(readsLater ? step.readAtSamples : -step.readAtSamples);
    if (step.withinMaxSamples.value_or(0) > 0) return allWithin(step, readsLater, distance);
    const Pattern beside = distance == 0 ? step.other : Pattern{};
    const ConditionId edges = step.withinMaxSamples ? conditions_.allEdgesWith(step.edges, beside)
                                                    : conditions_.anyEdgeWith(step.edges, beside);
    if (distance == 0) return moment(MomentWay::Plain{edges}, 0);
    const ConditionId read = conditions_.holds(step.other);
    if (readsLater) return moment(MomentWay::EdgeReadLater{edges, read, words::QuietStep(distance)}, distance);
    moment(MomentWay::EdgeReadEarlier{edges, read, words::QuietStep(distance)}, distance);
  }

  void operator()(const BoundPulseStep& step) {
    Pattern level;
    level.levels = {{step.line, step.level}};
    lasted(level, step.width);
  }

  void operator()(const BoundIntervalStep& step) {
    const ConditionId edges = conditions_.edge(step.edge);
    if (step.width.rule != WidthRule::Longer) length(edges, edges, edges, step.width);
    if (canBeTooLong(step.width)) quiet(edges, step.width.provenAfterSamples);
  }

  void operator()(const BoundQuietStep& step) { quiet(conditions_.anyEdgeOf(step.lines), step.quietSamples); }

  void operator()(const BoundPatternStep& step) {
    switch (step.rule) {
      case PatternRule::Is:
        return moment(MomentWay::Plain{conditions_.holds(step.pattern)}, 0);
      case PatternRule::Entered:
        return moment(MomentWay::Plain{conditions_.begins(step.pattern)}, 0);
      case PatternRule::Left:
        return moment(MomentWay::Plain{conditions_.ends(step.pattern)}, 0);
      case PatternRule::Lasts:
        return held(step.pattern, step.lastsSamples);
      case PatternRule::Lasted:
        return lasted(step.pattern, step.width);
    }
  }

  void operator()(const BoundEdgeCountStep& step) {
    const ConditionId edges = conditions_.edge(step.edge);
    if (const auto* pause = std::get_if<BoundAfterPause>(&step.counted)) {
      constexpr uint64_t kEdgeThatBegins = 1;
      const words::Pauses pauses(pause->pauseSamples);
      if (numberIn(step) == kEdgeThatBegins) moment(MomentWay::FirstEdgeAfterPause{edges, pauses}, 0);
      return span(pauses, edges, countsIn(step, kEdgeThatBegins));
    }
    if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      const ConditionId bounds = conditions_.edge(between->edge);
      return span(SpanWay::Between{bounds, bounds}, edges, countsIn(step));
    }
    std::optional<CountFromStartWay::Level> level;
    if (const auto* lasting = std::get_if<WhileLevel>(&step.counted)) {
      Pattern lasts;
      lasts.levels = {lasting->level};
      const SpanWay::Between bounds{conditions_.begins(lasts), conditions_.ends(lasts)};
      span(bounds, edges, countsIn(step));
      level = {conditions_.holds(lasts), bounds.ends};
    }
    if (const auto number = numberIn(step)) ways_.push_back(CountFromStartWay(edges, level, *number, limits_));
  }

  void operator()(const BoundSetupHoldStep& step) {
    const ConditionId clock = conditions_.edge(step.clock);
    const ConditionId data = conditions_.anyEdgeOf(step.data);
    moment(MomentWay::Plain{conditions_.both(clock, data)}, 0);
    soonAfter(data, clock, step.setupMaxSamples.value_or(0));
    soonAfter(clock, data, step.holdMaxSamples.value_or(0));
  }

  void operator()(const BoundWaitStep& step) {
    if (step.waitSamples > limits_.most) return;
    ways_.push_back(MeasuredWay(MeasuredWay::Wait{words::QuietStep((std::max)(step.waitSamples, limits_.least))}));
  }

  void operator()(const BoundDecodedStep& step) {
    decoded_.emplace_back(step, lanes_.laneOf(step), limits_, completesAtRun_);
  }

 private:
  void moment(MomentWay::Source source, uint64_t distance) {
    const Limits limits = laterThan(distance, limits_);
    if (limits.least > limits.most) return;
    ways_.push_back(MomentWay(std::move(source), limits, completesAtRun_));
  }

  static bool canBeTooLong(const BoundWidth& width) {
    return width.rule == WidthRule::Longer || width.rule == WidthRule::Outside;
  }

  void quiet(ConditionId edges, uint64_t samples) {
    if (samples > limits_.most) return;
    ways_.push_back(MeasuredWay(MeasuredWay::Quiet{edges, words::QuietAfterStep(samples, limits_)}));
  }

  void held(const Pattern& pattern, uint64_t samples) {
    if (samples > limits_.most) return;
    ways_.push_back(
        MeasuredWay(MeasuredWay::Held{conditions_.holds(pattern), words::LastsAfterStep(samples, limits_)}));
  }

  void lasted(const Pattern& pattern, const BoundWidth& width) {
    const ConditionId ends = conditions_.ends(pattern);
    if (width.rule != WidthRule::Longer) length(conditions_.begins(pattern), ends, ends, width);
    if (canBeTooLong(width)) held(pattern, width.provenAfterSamples);
  }

  void length(ConditionId begins, ConditionId ends, ConditionId edges, const BoundWidth& width) {
    if (width.minSamples > width.maxSamples) return;
    constexpr bool endCloses = true;
    span(SpanWay::Between{begins, ends}, edges,
         {SpanWay::Length{words::LaterStep(width.minSamples, width.maxSamples), endCloses}});
  }

  void soonAfter(ConditionId earlier, ConditionId later, uint64_t mostSamples) {
    if (mostSamples == 0) return;
    constexpr bool endCloses = false;
    span(SpanWay::Between{earlier, later}, later, {SpanWay::Length{words::LaterStep(1, mostSamples), endCloses}});
  }

  void span(SpanWay::Bounds bounds, ConditionId edges, std::vector<SpanWay::Measure> measures) {
    if (!measures.empty()) ways_.push_back(SpanWay(std::move(bounds), edges, std::move(measures), limits_));
  }

  static std::optional<uint64_t> numberIn(const BoundEdgeCountStep& step) {
    switch (step.rule) {
      case CountRule::Number:
        return step.low;
      case CountRule::More:
        return uint64_t{step.low} + 1;
      case CountRule::Outside:
        return uint64_t{step.high} + 1;
      case CountRule::Fewer:
      case CountRule::Between:
        break;
    }
    return std::nullopt;
  }

  struct Counts {
    uint64_t least;
    uint64_t most;
  };

  static std::optional<Counts> countsAtEnd(const BoundEdgeCountStep& step) {
    if (step.rule == CountRule::Between) return Counts{step.low, step.high};
    const bool fewer = step.rule == CountRule::Fewer || step.rule == CountRule::Outside;
    if (!fewer || step.low == 0) return std::nullopt;
    return Counts{0, uint64_t{step.low} - 1};
  }

  static std::vector<SpanWay::Measure> countsIn(const BoundEdgeCountStep& step, uint64_t countedAtBegin = 0) {
    std::vector<SpanWay::Measure> measures;
    if (const auto number = numberIn(step); number && *number > countedAtBegin) {
      measures.push_back(SpanWay::NthEdge{words::CountStep(*number - countedAtBegin)});
    }
    if (const auto counts = countsAtEnd(step); counts && counts->most >= countedAtBegin) {
      const uint64_t least = counts->least - (std::min)(counts->least, countedAtBegin);
      measures.push_back(SpanWay::EdgesAtEnd{words::EdgeCountStep(least, counts->most - countedAtBegin)});
    }
    return measures;
  }

  void allWithin(const BoundEdgeStep& step, bool readsLater, uint64_t distance) {
    Limits limits = limits_;
    if (readsLater) {
      if (limits.most < distance) return;
      limits.least -= (std::min)(limits.least, distance);
      limits.most -= distance;
    } else {
      limits = laterThan(distance, limits);
      if (limits.least > limits.most) return;
    }
    std::vector<ConditionId> edges;
    for (const LineEdge& edge : step.edges) edges.push_back(conditions_.edge(edge));
    std::optional<ConditionId> read;
    if (step.other != Pattern{} || distance != 0) read = conditions_.holds(step.other);
    ways_.push_back(TogetherWay(std::move(edges), *step.withinMaxSamples, read, step.readAtSamples, limits));
  }

  Limits limits_;
  bool completesAtRun_;
  BlockConditions& conditions_;
  ItemLanes& lanes_;
  std::vector<Way> ways_;
  std::vector<DecodedWay> decoded_;
};

}

StepWays waysOf(const BoundStep& step, bool isFirst, BlockConditions& conditions, ItemLanes& lanes) {
  WaysOf ways(step, isFirst, conditions, lanes);
  if (const auto* plain = std::get_if<BoundPlainStep>(&step.kind)) {
    std::visit(ways, *plain);
  } else {
    for (const BoundPlainStep& part : std::get<BoundAnyOfStep>(step.kind).parts) std::visit(ways, part);
  }
  return std::move(ways).ways();
}

}
