/*
 * SPDX-License-Identifier: MIT
 */

#include "match_width.h"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

#include "each_kind.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

namespace {

using words::Word;

constexpr uint64_t kWordSamples = 64;
constexpr size_t kFirstWords = 2;

struct Measured {
  Pattern pattern;
  std::optional<EdgeKind> edgesOf;
};

std::optional<Measured> measuredBy(const BoundStep& step) {
  const auto* plain = std::get_if<BoundPlainStep>(&step.kind);
  if (plain == nullptr) return std::nullopt;
  using Answer = std::optional<Measured>;
  return std::visit(
      Overloaded{[](const BoundPulseStep& pulse) -> Answer {
                   return Measured{{{{pulse.line, pulse.level}}, std::nullopt}, std::nullopt};
                 },
                 [](const BoundIntervalStep& interval) -> Answer {
                   return Measured{{{{interval.edge.line, Level::High}}, std::nullopt}, interval.edge.kind};
                 },
                 [](const BoundPatternStep& pattern) -> Answer {
                   if (pattern.rule != PatternRule::Lasted) return std::nullopt;
                   return Measured{pattern.pattern, std::nullopt};
                 },
                 [](const OneOf<BoundEdgeStep, BoundQuietStep, BoundEdgeCountStep, BoundSetupHoldStep, BoundWaitStep,
                                BoundDecodedStep> auto&) -> Answer { return std::nullopt; }},
      *plain);
}

class Held {
 public:
  Held(const BoundRow& row, const LineSource& source, const Measured& measured)
      : row_(row), source_(source), measured_(measured), bytes_(row.places.size()), lines_(row.places.size()) {
    for (const LineLevel& level : measured.pattern.levels) used_.push_back(level.line);
    if (measured.pattern.value) {
      used_.insert(used_.end(), measured.pattern.value->lines.begin(), measured.pattern.value->lines.end());
    }
    std::ranges::sort(used_);
    used_.erase(std::ranges::unique(used_).begin(), used_.end());
  }

  std::expected<void, std::string> load(uint64_t first, size_t count) {
    const size_t before = first == 0 ? 0 : 1;
    for (const LineId line : used_) {
      bytes_[line].assign((count + before) * 8, 0);
      if (auto read = source_.read(row_.places[line], (first - before) * kWordSamples, bytes_[line]); !read) {
        return read;
      }
      lines_[line] = {bytes_[line], std::nullopt};
    }
    words::Condition tests;
    for (const LineLevel& level : measured_.pattern.levels) {
      tests.push_back({level.line, level.level == Level::High ? words::StepTest::kHigh : words::StepTest::kLow});
    }
    held_.assign(count + before, 0);
    words::conditionWords(lines_, tests, 0, held_);
    if (const auto& value = measured_.pattern.value) {
      words::BlockWords inRange;
      const std::span<Word> in = std::span(inRange).first(held_.size());
      words::valueWords(lines_, value->lines, value->lowest, value->highest, 0, in);
      for (size_t i = 0; i < held_.size(); ++i) held_[i] &= in[i] ^ (value->inverted ? words::kAll : 0);
    }
    skip_ = before;
    return {};
  }

  Word held(size_t i) const { return held_[i + skip_]; }
  Word heldBefore(size_t i) const {
    const Word carried = i + skip_ == 0 ? held_[0] & 1 : held_[i + skip_ - 1] >> 63;
    return (held_[i + skip_] << 1) | carried;
  }

 private:
  const BoundRow& row_;
  const LineSource& source_;
  const Measured& measured_;
  std::vector<std::vector<uint8_t>> bytes_;
  std::vector<words::LineBytes> lines_;
  std::vector<LineId> used_;
  std::vector<Word> held_;
  size_t skip_ = 0;
};

Word eventWord(const Held& held, size_t i, EdgeKind kind) {
  const Word now = held.held(i);
  const Word before = held.heldBefore(i);
  if (kind == EdgeKind::Rising) return now & ~before;
  if (kind == EdgeKind::Falling) return ~now & before;
  return now ^ before;
}

}

std::expected<std::optional<uint64_t>, std::string> matchWidth(const BoundRow& row, const LineSource& source,
                                                               uint64_t sample) {
  if (row.steps.empty() || sample == 0 || sample >= source.samples()) return std::optional<uint64_t>();
  const std::optional<Measured> measured = measuredBy(row.steps.back());
  if (!measured) return std::optional<uint64_t>();
  Held held(row, source, *measured);

  const uint64_t word = sample / kWordSamples;
  const Word bit = Word{1} << (sample % kWordSamples);
  if (auto loaded = held.load(word, 1); !loaded) return std::unexpected(loaded.error());
  const bool ends = measured->edgesOf ? (eventWord(held, 0, *measured->edgesOf) & bit) != 0
                                      : (held.heldBefore(0) & ~held.held(0) & bit) != 0;
  if (!ends) return std::optional<uint64_t>();

  uint64_t end = sample;
  for (size_t count = kFirstWords; end > 0; count = (std::min)(count * 2, words::kBlockWords - 1)) {
    const uint64_t last = (end - 1) / kWordSamples;
    const uint64_t first = last + 1 > count ? last + 1 - count : 0;
    if (auto loaded = held.load(first, static_cast<size_t>(last - first + 1)); !loaded) {
      return std::unexpected(loaded.error());
    }
    for (uint64_t at = last + 1; at-- > first;) {
      const auto i = static_cast<size_t>(at - first);
      Word starts = eventWord(held, i, measured->edgesOf.value_or(EdgeKind::Rising));
      if (end < (at + 1) * kWordSamples) starts &= words::below(static_cast<unsigned>(end - at * kWordSamples));
      if (starts == 0) continue;
      const uint64_t found = at * kWordSamples + kWordSamples - 1 - static_cast<unsigned>(std::countl_zero(starts));
      return std::optional<uint64_t>(sample - found);
    }
    end = first * kWordSamples;
  }
  return std::optional<uint64_t>();
}

}
