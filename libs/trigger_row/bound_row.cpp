/*
 * SPDX-License-Identifier: MIT
 */

#include "bound_row.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <string_view>

#include "asked_items.h"
#include "decoder_stack.h"
#include "each_kind.h"
#include "mul_div.h"
#include "numbers_as_text.h"
#include "magnitude.h"

namespace bitoscope::trigger_row {

using display_text::formatTime;

namespace {

struct LeastTime {
  uint64_t samples = 0;
  Duration time;
};

LeastTime leastOf(const Width& width, const BoundWidth& bound) {
  if (width.rule == WidthRule::Longer) return {bound.provenAfterSamples, width.low};
  if (width.rule == WidthRule::Between) return {bound.minSamples, width.low};
  return {};
}

LeastTime leastOf(const PlainStep& step, const BoundPlainStep& bound) {
  return std::visit(
      Overloaded{
          [&](const EdgeStep& edge) {
            return LeastTime{display_text::magnitudeOf(std::get<BoundEdgeStep>(bound).readAtSamples),
                             Duration{display_text::magnitudeOf(edge.readAtPicoseconds)}};
          },
          [&](const PulseStep& pulse) { return leastOf(pulse.width, std::get<BoundPulseStep>(bound).width); },
          [&](const IntervalStep& interval) {
            return leastOf(interval.width, std::get<BoundIntervalStep>(bound).width);
          },
          [&](const QuietStep& quiet) {
            return LeastTime{std::get<BoundQuietStep>(bound).quietSamples, quiet.time};
          },
          [&](const PatternStep& pattern) {
            const BoundPatternStep& boundPattern = std::get<BoundPatternStep>(bound);
            if (pattern.rule == PatternRule::Lasts) return LeastTime{boundPattern.lastsSamples, pattern.time};
            if (pattern.rule == PatternRule::Lasted) return leastOf(pattern.width, boundPattern.width);
            return LeastTime{};
          },
          [&](const WaitStep& wait) { return LeastTime{std::get<BoundWaitStep>(bound).waitSamples, wait.time}; },
          [](const OneOf<EdgeCountStep, SetupHoldStep, DecodedStep> auto&) { return LeastTime{}; }},
      step);
}

struct Refusal {
  std::string text;
  std::optional<Line> notCaptured;
};

class Binder {
 public:
  Binder(const RowSpec& row, std::span<const uint32_t> captured, uint64_t rateMilliHz,
         std::span<const trigger_items::Vocabulary> vocabularies, BoundRow& bound)
      : row_(row), captured_(captured), rate_(rateMilliHz), vocabularies_(vocabularies), bound_(bound) {}

  void decoders() {
    std::vector<DecoderId> named;
    for (const Step& step : row_.steps) std::ranges::copy(decodersIn(step), std::back_inserter(named));
    const std::vector<DecoderId> used = withThoseTheyRead(row_.decoders, named);
    for (const DecoderId id : used) {
      BoundDecoder bound{id, placesOf(id)};
      for (const auto& [input, read] : row_.decoders[id].reads) {
        const auto from = std::ranges::find(used, read.decoder) - used.begin();
        bound.reads.push_back({input, static_cast<uint32_t>(from), read.output});
      }
      bound_.decoders.push_back(std::move(bound));
      if (!std::ranges::contains(named, id)) continue;
      BoundSource source{id, row_.decoders[id].name, {}};
      for (const DecoderId below : withThoseTheyRead(row_.decoders, {{id}})) {
        std::ranges::copy(placesOf(below), std::back_inserter(source.places));
      }
      bound_.sources.push_back(std::move(source));
    }
  }

  std::expected<BoundStep, Refusal> step(const Step& step) {
    BoundStep bound;
    if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
      bound.kind = std::visit(*this, *plain);
    } else {
      BoundAnyOfStep any;
      for (const PlainStep& part : std::get<AnyOfStep>(step.kind).parts) any.parts.push_back(std::visit(*this, part));
      bound.kind = std::move(any);
    }
    if (step.atLeast) bound.minSamples = limit(*step.atLeast, samplesAtLeast);
    if (step.atMost) bound.maxSamples = limit(*step.atMost, samplesAtMost);
    if (bound.minSamples && bound.maxSamples && *bound.minSamples > *bound.maxSamples) {
      refuseEmpty(*step.atLeast, *step.atMost);
    }
    if (bound.maxSamples && !refusal_) refuseTooLong(step, bound, *step.atMost);
    for (const LineLevel& level : step.during) bound.during.push_back(at(level));
    for (const LineEdge& edge : step.without) bound.without.push_back(at(edge));
    if (refusal_) return std::unexpected(*refusal_);
    return bound;
  }

  BoundPlainStep operator()(const EdgeStep& step) {
    BoundEdgeStep bound;
    for (const LineEdge& edge : step.edges) bound.edges.push_back(at(edge));
    if (step.allWithin) {
      bound.withinMaxSamples = step.allWithin->picoseconds == 0 ? 0 : limit(*step.allWithin, samplesAtMost);
    }
    bound.other = at(step.other);
    bound.readAtSamples = nearestSamples(step.readAtPicoseconds);
    return bound;
  }

  BoundPlainStep operator()(const PulseStep& step) {
    return BoundPulseStep{place(step.line), step.level, at(step.width)};
  }

  BoundPlainStep operator()(const IntervalStep& step) {
    const BoundIntervalStep bound{at(step.edge), at(step.width)};
    if (step.edge.kind != EdgeKind::Either) refuseBelowTwoSamples(bound.width, step);
    return bound;
  }

  BoundPlainStep operator()(const QuietStep& step) {
    BoundQuietStep bound;
    for (const LineId id : step.lines) bound.lines.push_back(place(id));
    bound.quietSamples = limit(step.time, samplesAtLeast);
    return bound;
  }

  BoundPlainStep operator()(const PatternStep& step) {
    BoundPatternStep bound;
    bound.pattern = at(step.pattern);
    bound.rule = step.rule;
    if (step.rule == PatternRule::Lasts) bound.lastsSamples = limit(step.time, samplesAtLeast);
    if (step.rule == PatternRule::Lasted) bound.width = at(step.width);
    return bound;
  }

  BoundPlainStep operator()(const EdgeCountStep& step) {
    BoundEdgeCountStep bound;
    bound.edge = at(step.edge);
    if (const auto* pause = std::get_if<AfterPause>(&step.counted)) {
      bound.counted = BoundAfterPause{limit(pause->pause, samplesAtLeast)};
    } else if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) {
      bound.counted = BetweenEdges{at(between->edge)};
    } else if (const auto* level = std::get_if<WhileLevel>(&step.counted)) {
      bound.counted = WhileLevel{at(level->level)};
    } else {
      bound.counted = AfterStepBefore{};
    }
    bound.rule = step.rule;
    bound.low = step.low;
    bound.high = step.high;
    return bound;
  }

  BoundPlainStep operator()(const SetupHoldStep& step) {
    BoundSetupHoldStep bound;
    bound.clock = at(step.clock);
    for (const LineId id : step.data) bound.data.push_back(place(id));
    if (step.setup.picoseconds != 0) bound.setupMaxSamples = limit(step.setup, samplesLessThan);
    if (step.hold.picoseconds != 0) bound.holdMaxSamples = limit(step.hold, samplesLessThan);
    return bound;
  }

  BoundPlainStep operator()(const WaitStep& step) { return BoundWaitStep{limit(step.time, samplesAtLeast)}; }

  BoundPlainStep operator()(const DecodedStep& step) {
    if (!decodersAreThere(step.decoder)) return BoundDecodedStep{};
    const trigger_items::Vocabulary& vocabulary = vocabularies_[step.decoder];
    auto rule = trigger_items::ruleOf(step.items, vocabulary);
    if (!rule) refuse(rule.error());
    return BoundDecodedStep{sourceOf(step.decoder), std::move(rule).value_or(trigger_items::ItemStepRule{}),
                            vocabulary};
  }

 private:
  std::optional<uint32_t> capturedPlace(LineId id) const {
    const auto found = std::ranges::find(captured_, row_.lines[id].deviceChannel);
    if (found == captured_.end()) return std::nullopt;
    return static_cast<uint32_t>(found - captured_.begin());
  }

  std::vector<uint32_t> placesOf(DecoderId id) const {
    std::vector<uint32_t> places;
    for (const DecoderLine& line : row_.decoders[id].lines) places.push_back(capturedPlace(line.line).value_or(0));
    return places;
  }

  LineId place(LineId id) {
    const auto captured = capturedPlace(id);
    if (!captured) {
      refuseLine(id, {});
      return 0;
    }
    std::vector<uint32_t>& places = bound_.places;
    const auto used = std::ranges::find(places, *captured);
    const LineId index = static_cast<LineId>(used - places.begin());
    if (used == places.end()) places.push_back(*captured);
    return index;
  }

  bool decodersAreThere(DecoderId id) {
    for (const DecoderId needed : withThoseTheyRead(row_.decoders, {{id}})) {
      const RowDecoder& decoder = row_.decoders[needed];
      if (needed < vocabularies_.size() && !vocabularies_[needed].rows.empty()) continue;
      refuse(std::format("decoder '{}' ({}) is not available", decoder.name, decoder.decoder));
      return false;
    }
    return true;
  }

  uint32_t sourceOf(DecoderId id) {
    for (const DecoderId needed : withThoseTheyRead(row_.decoders, {{id}})) {
      for (const DecoderLine& line : row_.decoders[needed].lines) {
        if (!capturedPlace(line.line)) refuseLine(line.line, std::format("decoder '{}': ", row_.decoders[needed].name));
      }
    }
    return static_cast<uint32_t>(std::ranges::find(bound_.sources, id, &BoundSource::decoder) - bound_.sources.begin());
  }

  LineLevel at(const LineLevel& level) { return {place(level.line), level.level}; }

  LineEdge at(const LineEdge& edge) { return {place(edge.line), edge.kind}; }

  Pattern at(const Pattern& pattern) {
    Pattern bound;
    for (const LineLevel& level : pattern.levels) bound.levels.push_back(at(level));
    if (pattern.value) {
      bound.value = *pattern.value;
      for (LineId& id : bound.value->lines) id = place(id);
    }
    return bound;
  }

  BoundWidth at(const Width& width) {
    BoundWidth bound;
    bound.rule = width.rule;
    switch (width.rule) {
      case WidthRule::Shorter:
        bound.minSamples = 1;
        bound.maxSamples = limit(width.low, samplesLessThan);
        if (bound.maxSamples == 0) {
          refuse(std::format("nothing is shorter than {} here: one sample is {}", formatTime(width.low.picoseconds),
                             sampleText()));
        }
        break;
      case WidthRule::Longer:
        bound.provenAfterSamples = limit(width.low, samplesAtMost);
        break;
      case WidthRule::Between:
        bound.minSamples = limit(width.low, samplesAtLeast);
        bound.maxSamples = limit(width.high, samplesAtMost);
        if (bound.minSamples > bound.maxSamples) refuseEmpty(width.low, width.high);
        break;
      case WidthRule::Outside:
        bound.minSamples = 1;
        bound.maxSamples = limit(width.low, samplesLessThan);
        bound.provenAfterSamples = limit(width.high, samplesAtMost);
        break;
    }
    return bound;
  }

  std::string sampleText() const { return formatTime((kPicosecondsPerSecondTimesMilli + rate_ - 1) / rate_); }

  void refuseTooLong(const Step& step, const BoundStep& bound, Duration atMost) {
    LeastTime least;
    if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
      least = leastOf(*plain, std::get<BoundPlainStep>(bound.kind));
    } else {
      const auto& parts = std::get<AnyOfStep>(step.kind).parts;
      const auto& boundParts = std::get<BoundAnyOfStep>(bound.kind).parts;
      least = leastOf(parts[0], boundParts[0]);
      for (size_t i = 1; i < parts.size(); ++i) {
        const LeastTime other = leastOf(parts[i], boundParts[i]);
        if (other.samples < least.samples) least = other;
      }
    }
    if (least.samples <= *bound.maxSamples) return;
    std::string text = std::format("step takes at least {}, but may take at most {}", formatTime(least.time.picoseconds),
                                   formatTime(atMost.picoseconds));
    if (least.time <= atMost) text += std::format(": one sample is {}", sampleText());
    refuse(std::move(text));
  }

  void refuseEmpty(Duration low, Duration high) {
    refuse(std::format("no whole number of samples lies between {} and {}: one sample is {}",
                       formatTime(low.picoseconds), formatTime(high.picoseconds), sampleText()));
  }

  void refuseBelowTwoSamples(const BoundWidth& bound, const IntervalStep& step) {
    const bool shorter = step.width.rule == WidthRule::Shorter;
    if ((!shorter && step.width.rule != WidthRule::Between) || bound.maxSamples >= 2) return;
    const std::string_view direction = step.edge.kind == EdgeKind::Rising ? "rising" : "falling";
    if (shorter) {
      refuse(std::format("nothing is shorter than {} here: {} edges are at least 2 samples apart, one sample is {}",
                         formatTime(step.width.low.picoseconds), direction, sampleText()));
    } else {
      refuse(std::format("no two {} edges lie between {} and {} apart: one sample is {}", direction,
                         formatTime(step.width.low.picoseconds), formatTime(step.width.high.picoseconds), sampleText()));
    }
  }

  uint64_t limit(Duration d, uint64_t (*samples)(Duration, uint64_t)) {
    if (samplesAtMost(d, rate_) == 0) {
      refuse(std::format("{} is shorter than one sample, {}", formatTime(d.picoseconds), sampleText()));
    }
    return samples(d, rate_);
  }

  int64_t nearestSamples(int64_t picoseconds) const {
    const bool before = picoseconds < 0;
    const uint64_t magnitude = display_text::magnitudeOf(picoseconds);
    const auto samples =
        static_cast<int64_t>(fixed_math::mulDivRound(magnitude, rate_, kPicosecondsPerSecondTimesMilli));
    return before ? -samples : samples;
  }

  void refuse(std::string text) {
    if (!refusal_) refusal_ = Refusal{std::move(text), std::nullopt};
  }

  void refuseLine(LineId id, std::string_view reader) {
    const Line& line = row_.lines[id];
    if (!refusal_) refusal_ = Refusal{std::format("{}{}", reader, notCapturedText(line)), line};
  }

  const RowSpec& row_;
  std::span<const uint32_t> captured_;
  uint64_t rate_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
  BoundRow& bound_;
  std::optional<Refusal> refusal_;
};

}

std::expected<BoundRow, Problem> bind(const RowSpec& row, std::span<const uint32_t> capturedDeviceChannels,
                                      uint64_t rateMilliHz,
                                      std::span<const trigger_items::Vocabulary> vocabularies) {
  if (auto checked = check(row); !checked) return std::unexpected(std::move(checked.error()));
  if (rateMilliHz == 0) return std::unexpected(Problem{std::nullopt, "sample rate is 0"});
  BoundRow bound;
  bound.rateMilliHz = rateMilliHz;
  Binder binder(row, capturedDeviceChannels, rateMilliHz, vocabularies, bound);
  binder.decoders();
  for (size_t i = 0; i < row.steps.size(); ++i) {
    auto step = binder.step(row.steps[i]);
    if (!step) return std::unexpected(Problem{i, std::move(step.error().text), std::move(step.error().notCaptured)});
    bound.steps.push_back(std::move(*step));
  }
  return bound;
}

std::vector<uint32_t> rowsLookedAt(const BoundRow& row, uint32_t source) {
  std::vector<uint32_t> rows;
  const auto look = [&](const BoundPlainStep& plain) {
    const auto* decoded = std::get_if<BoundDecodedStep>(&plain);
    if (decoded && decoded->source == source && !std::ranges::contains(rows, decoded->items.row)) {
      rows.push_back(decoded->items.row);
    }
  };
  for (const BoundStep& step : row.steps) {
    if (const auto* plain = std::get_if<BoundPlainStep>(&step.kind)) {
      look(*plain);
    } else {
      for (const BoundPlainStep& part : std::get<BoundAnyOfStep>(step.kind).parts) look(part);
    }
  }
  return rows;
}

}
