/*
 * SPDX-License-Identifier: MIT
 */

#include "block_conditions.h"

#include <algorithm>
#include <utility>

namespace bitoscope::trigger_row {

using words::StepCombine;
using words::StepTest;
using words::Word;

namespace {

words::LineTest testOf(const LineLevel& level) {
  return {level.line, level.level == Level::High ? StepTest::kHigh : StepTest::kLow};
}

words::LineTest testOf(const LineEdge& edge) {
  switch (edge.kind) {
    case EdgeKind::Rising:
      return {edge.line, StepTest::kRising};
    case EdgeKind::Falling:
      return {edge.line, StepTest::kFalling};
    case EdgeKind::Either:
      break;
  }
  return {edge.line, StepTest::kEither};
}

LineLevel opposite(const LineLevel& level) {
  return {level.line, level.level == Level::High ? Level::Low : Level::High};
}

template <typename Item>
void append(words::Condition& tests, std::span<const Item> items) {
  for (const Item& item : items) tests.push_back(testOf(item));
}

}

ConditionId BlockConditions::holds(const Pattern& pattern) { return allEdgesWith({}, pattern); }

ConditionId BlockConditions::begins(const Pattern& pattern) { return change(pattern, true); }

ConditionId BlockConditions::ends(const Pattern& pattern) { return change(pattern, false); }

ConditionId BlockConditions::edge(const LineEdge& edge) { return allEdgesWith({&edge, 1}, {}); }

ConditionId BlockConditions::anyEdgeOf(std::span<const LineId> lines) {
  std::vector<LineEdge> edges;
  for (const LineId line : lines) edges.push_back({line, EdgeKind::Either});
  return anyEdgeWith(edges, {});
}

ConditionId BlockConditions::anyEdgeWith(std::span<const LineEdge> edges, const Pattern& pattern) {
  if (edges.size() == 1) return allEdgesWith(edges, pattern);
  Tests any{.tests = {}, .combine = StepCombine::kOr, .value = {}};
  append(any.tests, edges);
  const ConditionId anyEdge = add(std::move(any));
  return pattern == Pattern{} ? anyEdge : both(anyEdge, holds(pattern));
}

ConditionId BlockConditions::allEdgesWith(std::span<const LineEdge> edges, const Pattern& pattern) {
  Tests all{.tests = {}, .combine = StepCombine::kAnd, .value = pattern.value};
  append(all.tests, std::span<const LineLevel>(pattern.levels));
  append(all.tests, edges);
  return add(std::move(all));
}

ConditionId BlockConditions::both(ConditionId one, ConditionId other) { return add(Both{one, other}); }

ConditionId BlockConditions::broken(std::span<const LineLevel> during, std::span<const LineEdge> without) {
  Tests any{.tests = {}, .combine = StepCombine::kOr, .value = {}};
  for (const LineLevel& level : during) any.tests.push_back(testOf(opposite(level)));
  append(any.tests, without);
  return add(std::move(any));
}

std::optional<ConditionId> BlockConditions::anyOfSingleTests(std::span<const ConditionId> conditions) {
  if (conditions.empty()) return std::nullopt;
  if (conditions.size() == 1) return conditions.front();
  Tests any{.tests = {}, .combine = StepCombine::kOr, .value = {}};
  for (const ConditionId id : conditions) {
    const Tests* single = std::get_if<Tests>(&entries_[id].definition);
    if (!single || single->value || single->tests.size() != 1) return std::nullopt;
    any.tests.push_back(single->tests.front());
  }
  return add(std::move(any));
}

ConditionId BlockConditions::change(const Pattern& pattern, bool begins) {
  if (pattern.levels.size() == 1 && !pattern.value) {
    const LineLevel& level = pattern.levels.front();
    return edge({level.line, (level.level == Level::High) == begins ? EdgeKind::Rising : EdgeKind::Falling});
  }
  return add(Change{holds(pattern), begins});
}

ConditionId BlockConditions::add(Definition definition) {
  const auto same = std::ranges::find(entries_, definition, &Entry::definition);
  const auto id = static_cast<ConditionId>(same - entries_.begin());
  if (same == entries_.end()) entries_.push_back({.definition = std::move(definition)});
  return id;
}

void BlockConditions::startBlock(std::span<const words::LineBytes> lines, size_t firstWord, uint64_t base,
                                 size_t words) {
  lines_ = lines;
  firstWord_ = firstWord;
  base_ = base;
  words_ = words;
  for (Entry& entry : entries_) entry.ready = false;
}

std::span<const Word> BlockConditions::words(ConditionId id) {
  Entry& entry = entries_[id];
  const std::span<Word> out = std::span(entry.words).first(words_);
  if (!entry.ready) {
    std::visit([&](const auto& definition) { find(definition, out); }, entry.definition);
    entry.ready = true;
  }
  return out;
}

void BlockConditions::find(const Tests& tests, std::span<Word> out) {
  words::conditionWords(lines_, tests.tests, firstWord_, out, tests.combine);
  if (!tests.value) return;
  const BusValue& value = *tests.value;
  BlockWords scratch;
  const std::span<Word> inRange = std::span(scratch).first(out.size());
  words::valueWords(lines_, value.lines, value.lowest, value.highest, firstWord_, inRange);
  const Word flipped = value.inverted ? words::kAll : 0;
  for (size_t i = 0; i < out.size(); ++i) out[i] &= inRange[i] ^ flipped;
}

void BlockConditions::find(const Both& both, std::span<Word> out) {
  const std::span<const Word> one = words(both.one);
  const std::span<const Word> other = words(both.other);
  for (size_t i = 0; i < out.size(); ++i) out[i] = one[i] & other[i];
}

void BlockConditions::find(const Change& change, std::span<Word> out) {
  const std::span<const Word> holds = words(change.of);
  const auto& pattern = std::get<Tests>(entries_[change.of].definition);
  Word before = base_ == 0 ? holds[0] & 1 : Word{heldBeforeBlock(pattern)};
  for (size_t i = 0; i < out.size(); ++i) {
    const Word heldBefore = (holds[i] << 1) | before;
    out[i] = change.begins ? holds[i] & ~heldBefore : ~holds[i] & heldBefore;
    before = holds[i] >> 63;
  }
}

bool BlockConditions::heldBeforeBlock(const Tests& pattern) const {
  const auto high = [&](LineId line) {
    if (firstWord_ != 0) return (lines_[line].bytes[firstWord_ * 8 - 1] >> 7) != 0;
    return lines_[line].sampleBefore.value_or(false);
  };
  for (const words::LineTest& test : pattern.tests) {
    if (high(test.line) != (test.test == StepTest::kHigh)) return false;
  }
  if (!pattern.value) return true;
  uint64_t value = 0;
  for (size_t bit = 0; bit < pattern.value->lines.size(); ++bit) {
    if (high(pattern.value->lines[bit])) value |= uint64_t{1} << bit;
  }
  return (value >= pattern.value->lowest && value <= pattern.value->highest) != pattern.value->inverted;
}

}
