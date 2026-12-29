/*
 * SPDX-License-Identifier: MIT
 */

#include "row_spec.h"

#include <algorithm>
#include <format>
#include <span>
#include <string_view>

#include "decoder_stack.h"
#include "each_kind.h"
#include "numbers_as_text.h"

namespace bitoscope::trigger_row {

namespace {

using display_text::withThousands;
using Refusal = std::optional<std::string>;

constexpr size_t kMaxBusLines = 32;

class StepCheck {
 public:
  explicit StepCheck(const RowSpec& row) : lineCount_(row.lines.size()), decoderCount_(row.decoders.size()) {}

  Refusal step(const Step& step) {
    optionalTime(step.atLeast, "'not before' time");
    optionalTime(step.atMost, "'within' time");
    if (step.atLeast && step.atMost && *step.atLeast > *step.atMost) {
      refuse("'not before' time is above 'within' time");
    }
    for (const LineLevel& level : step.during) line(level.line);
    for (const LineEdge& edge : step.without) line(edge.line);
    if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
      std::visit(*this, *plain);
    } else {
      const auto& parts = std::get<AnyOfStep>(step.kind).parts;
      if (parts.empty()) refuse("'any of' has no part");
      for (const PlainStep& part : parts) std::visit(*this, part);
    }
    return refusal_;
  }

  void operator()(const EdgeStep& step) {
    if (step.edges.empty()) refuse("edge step has no edge");
    for (const LineEdge& edge : step.edges) line(edge.line);
    levelsAndValue(step.other);
  }

  void operator()(const PulseStep& step) {
    line(step.line);
    width(step.width);
  }

  void operator()(const IntervalStep& step) {
    line(step.edge.line);
    width(step.width);
  }

  void operator()(const QuietStep& step) {
    if (step.lines.empty()) refuse("quiet step has no line");
    for (const LineId id : step.lines) line(id);
    time(step.time, "quiet time");
  }

  void operator()(const PatternStep& step) {
    if (step.pattern.levels.empty() && !step.pattern.value) refuse("pattern has no level and no value");
    levelsAndValue(step.pattern);
    if (step.rule == PatternRule::Lasts) time(step.time, "pattern time");
    if (step.rule == PatternRule::Lasted) width(step.width);
  }

  void operator()(const EdgeCountStep& step) {
    line(step.edge.line);
    if (const auto* pause = std::get_if<AfterPause>(&step.counted)) time(pause->pause, "pause time");
    if (const auto* between = std::get_if<BetweenEdges>(&step.counted)) line(between->edge.line);
    if (const auto* level = std::get_if<WhileLevel>(&step.counted)) line(level->level.line);
    if (std::holds_alternative<AfterStepBefore>(step.counted) && step.rule != CountRule::Number &&
        step.rule != CountRule::More) {
      refuse("count after step before can only be 'number' or 'more'");
    }
    if (step.rule == CountRule::Number && step.low == 0) refuse("edge number is 0");
    if ((step.rule == CountRule::Between || step.rule == CountRule::Outside) && step.low > step.high) {
      refuse("low limit is above high limit");
    }
    if (step.rule == CountRule::Fewer && step.low == 0) refuse("number of edges is never fewer than 0");
    if (std::holds_alternative<AfterPause>(step.counted) &&
        ((step.rule == CountRule::Fewer && step.low == 1) || (step.rule == CountRule::Between && step.high == 0))) {
      refuse("count after pause is never below 1: edge that ends pause counts");
    }
  }

  void operator()(const SetupHoldStep& step) {
    line(step.clock.line);
    if (step.data.empty()) refuse("setup and hold step has no data line");
    for (const LineId id : step.data) line(id);
    if (step.setup.picoseconds == 0 && step.hold.picoseconds == 0) refuse("setup time and hold time are both 0");
  }

  void operator()(const WaitStep& step) { time(step.time, "wait time"); }

  void operator()(const DecodedStep& step) {
    if (step.decoder == kNoDecoder) refuse("decoder is missing");
    if (step.decoder >= decoderCount_) refuse(std::format("no decoder has id {}", step.decoder));
    if (auto checked = trigger_items::checkAsked(step.items); !checked) refuse(std::move(checked.error()));
  }

  Refusal decoder(const RowDecoder& decoder) {
    if (decoder.name.empty()) return "decoder has no name";
    if (decoder.decoder.empty()) refuse("kind of decoder is missing, such as spi");
    for (size_t i = 0; i < decoder.lines.size(); ++i) {
      const DecoderLine& used = decoder.lines[i];
      line(used.line);
      if (std::ranges::contains(kNoChannelNames, used.channel)) {
        refuse(std::format("channel '{}' cannot be named in trigger", used.channel));
      }
      const auto before = std::span(decoder.lines).first(i);
      if (std::ranges::contains(before, used.channel, &DecoderLine::channel)) {
        refuse(std::format("channel '{}' is given twice", used.channel));
      }
    }
    for (const auto& [input, read] : decoder.reads) reads(decoder, input, read);
    return refusal_ ? std::optional(std::format("decoder '{}': {}", decoder.name, *refusal_)) : std::nullopt;
  }

 private:
  void refuse(std::string text) {
    if (!refusal_) refusal_ = std::move(text);
  }

  void reads(const RowDecoder& decoder, const std::string& input, const ReadOutput& read) {
    if (std::ranges::contains(kNoChannelNames, input)) {
      refuse(std::format("input '{}' cannot be named in trigger", input));
    }
    if (std::ranges::contains(decoder.lines, input, &DecoderLine::channel)) {
      refuse(std::format("'{}' is given as channel and as input", input));
    }
    if (read.decoder == kNoDecoder) refuse(std::format("decoder that input '{}' reads is missing", input));
    if (read.decoder >= decoderCount_) refuse(std::format("no decoder has id {}", read.decoder));
    if (read.output.empty()) refuse(std::format("output that input '{}' reads is missing", input));
    if (read.output.contains('.')) refuse(std::format("output '{}' cannot be named in trigger", read.output));
  }

  void line(LineId id) {
    if (id == kNoLine) refuse("line is missing");
    if (id >= lineCount_) refuse(std::format("no line has id {}", id));
  }

  void time(Duration d, std::string_view what) {
    if (d.picoseconds == 0) refuse(std::format("{} is 0", what));
  }

  void optionalTime(const std::optional<Duration>& d, std::string_view what) {
    if (d) time(*d, what);
  }

  void width(const Width& width) {
    time(width.low, "width limit");
    if (width.rule != WidthRule::Between && width.rule != WidthRule::Outside) return;
    time(width.high, "width limit");
    if (width.low > width.high) refuse("low limit is above high limit");
  }

  void levelsAndValue(const Pattern& pattern) {
    for (const LineLevel& level : pattern.levels) line(level.line);
    if (!pattern.value) return;
    const BusValue& value = *pattern.value;
    for (const LineId id : value.lines) line(id);
    const size_t width = value.lines.size();
    if (width == 0) refuse("bus has no line");
    if (width > kMaxBusLines) {
      refuse(std::format("bus has {} lines, at most {} are possible", width, kMaxBusLines));
    }
    if (value.lowest > value.highest) {
      refuse(std::format("lowest value {} is above highest value {}", withThousands(value.lowest),
                         withThousands(value.highest)));
    }
    if (width < kMaxBusLines && (value.highest >> width) != 0) {
      refuse(std::format("value {} does not fit bus of {} lines", withThousands(value.highest), width));
    }
    if (value.inverted && width >= 1 && width <= kMaxBusLines && value.lowest == 0 &&
        value.highest == (UINT32_MAX >> (kMaxBusLines - width))) {
      refuse(std::format("no value of bus of {} lines lies outside 0 to {}", width, withThousands(value.highest)));
    }
  }

  size_t lineCount_;
  size_t decoderCount_;
  Refusal refusal_;
};

Refusal tooMany(size_t count, std::string_view what, size_t most) {
  if (count <= most) return std::nullopt;
  return std::format("{} {}, at most {} are possible", withThousands(count), what, most);
}

struct LongestLineList {
  size_t operator()(const EdgeStep& step) const { return (std::max)(step.edges.size(), step.other.levels.size()); }
  size_t operator()(const QuietStep& step) const { return step.lines.size(); }
  size_t operator()(const PatternStep& step) const { return step.pattern.levels.size(); }
  size_t operator()(const SetupHoldStep& step) const { return step.data.size(); }
  size_t operator()(const OneOf<PulseStep, IntervalStep, EdgeCountStep, WaitStep, DecodedStep> auto&) const { return 0; }
};

Refusal sizesRefusal(const Step& step) {
  size_t lines = (std::max)(step.during.size(), step.without.size());
  if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
    lines = (std::max)(lines, std::visit(LongestLineList{}, *plain));
  } else {
    const auto& parts = std::get<AnyOfStep>(step.kind).parts;
    if (Refusal refusal = tooMany(parts.size(), "parts of 'any of'", kMostParts)) return refusal;
    for (const PlainStep& part : parts) lines = (std::max)(lines, std::visit(LongestLineList{}, part));
  }
  return tooMany(lines, "lines", kMostLines);
}

Refusal sizesRefusal(const RowDecoder& decoder) {
  Refusal refusal = tooMany(decoder.lines.size(), "channels", kMostLines);
  if (!refusal) refusal = tooMany(decoder.reads.size(), "inputs", kMostDecoders);
  return refusal ? std::optional(std::format("decoder '{}': {}", decoder.name, *refusal)) : std::nullopt;
}

Refusal circleRefusal(const std::vector<RowDecoder>& decoders) {
  const std::vector<DecoderId> circle = circleIn(decoders);
  if (circle.empty()) return std::nullopt;
  if (circle.size() == 1) return std::format("decoder '{}' cannot read its own output", decoders[circle[0]].name);
  std::string names;
  for (const DecoderId id : circle) names += std::format("{}'{}'", names.empty() ? "" : ", ", decoders[id].name);
  return std::format("decoders {} read each other in circle", names);
}

}

bool Width::operator==(const Width& other) const {
  if (rule != other.rule || low != other.low) return false;
  return (rule != WidthRule::Between && rule != WidthRule::Outside) || high == other.high;
}

bool PatternStep::operator==(const PatternStep& other) const {
  if (rule != other.rule || pattern != other.pattern) return false;
  if (rule == PatternRule::Lasts) return time == other.time;
  return rule != PatternRule::Lasted || width == other.width;
}

bool EdgeCountStep::operator==(const EdgeCountStep& other) const {
  if (rule != other.rule || edge != other.edge || counted != other.counted || low != other.low) return false;
  return (rule != CountRule::Between && rule != CountRule::Outside) || high == other.high;
}

StepKind kindOf(const PlainStep& step) {
  return std::visit(Overloaded{[](const EdgeStep&) { return StepKind::Edge; },
                               [](const PulseStep&) { return StepKind::Pulse; },
                               [](const IntervalStep&) { return StepKind::Interval; },
                               [](const QuietStep&) { return StepKind::Quiet; },
                               [](const PatternStep&) { return StepKind::Pattern; },
                               [](const EdgeCountStep&) { return StepKind::EdgeCount; },
                               [](const SetupHoldStep&) { return StepKind::SetupHold; },
                               [](const WaitStep&) { return StepKind::Wait; },
                               [](const DecodedStep&) { return StepKind::Decoded; }},
                    step);
}

std::vector<DecoderId> decodersIn(const Step& step) {
  std::vector<DecoderId> decoders;
  const auto add = [&](const PlainStep& plain) {
    const auto* decoded = std::get_if<DecodedStep>(&plain);
    if (decoded != nullptr && !std::ranges::contains(decoders, decoded->decoder)) decoders.push_back(decoded->decoder);
  };
  if (const auto* plain = std::get_if<PlainStep>(&step.kind)) {
    add(*plain);
  } else {
    std::ranges::for_each(std::get<AnyOfStep>(step.kind).parts, add);
  }
  return decoders;
}

std::expected<void, Problem> checkSizes(const RowSpec& row) {
  if (row.steps.size() > kMaxSteps) {
    return std::unexpected(Problem{std::nullopt, std::format("row has more than {} steps", kMaxSteps)});
  }
  Refusal refusal = tooMany(row.lines.size(), "lines", kMostLines);
  if (!refusal) refusal = tooMany(row.decoders.size(), "decoders", kMostDecoders);
  for (size_t i = 0; i < row.decoders.size() && !refusal; ++i) refusal = sizesRefusal(row.decoders[i]);
  if (refusal) return std::unexpected(Problem{std::nullopt, std::move(*refusal)});
  for (size_t i = 0; i < row.steps.size(); ++i) {
    if ((refusal = sizesRefusal(row.steps[i]))) return std::unexpected(Problem{i, std::move(*refusal)});
  }
  return {};
}

std::expected<void, Problem> check(const RowSpec& row) {
  if (row.steps.empty()) return std::unexpected(Problem{std::nullopt, "row has no step"});
  if (auto sizes = checkSizes(row); !sizes) return sizes;
  for (size_t i = 0; i < row.lines.size(); ++i) {
    if (row.lines[i].deviceChannel > kMostDeviceChannel) {
      return std::unexpected(
          Problem{std::nullopt, std::format("line '{}' is on channel {}; channels are 0 to {}", row.lines[i].name,
                                            row.lines[i].deviceChannel, kMostDeviceChannel)});
    }
    for (size_t j = 0; j < i; ++j) {
      if (row.lines[i].name == row.lines[j].name) {
        return std::unexpected(Problem{std::nullopt, std::format("two lines are named '{}'", row.lines[i].name)});
      }
    }
  }
  for (size_t i = 0; i < row.decoders.size(); ++i) {
    for (size_t j = 0; j < i; ++j) {
      if (row.decoders[i].name == row.decoders[j].name) {
        return std::unexpected(Problem{std::nullopt, std::format("two decoders are named '{}'", row.decoders[i].name)});
      }
    }
    if (Refusal refusal = StepCheck(row).decoder(row.decoders[i])) {
      return std::unexpected(Problem{std::nullopt, std::move(*refusal)});
    }
  }
  if (Refusal refusal = circleRefusal(row.decoders)) return std::unexpected(Problem{std::nullopt, std::move(*refusal)});
  for (size_t i = 0; i < row.steps.size(); ++i) {
    if (Refusal refusal = StepCheck(row).step(row.steps[i])) {
      return std::unexpected(Problem{i, std::move(*refusal)});
    }
  }
  return {};
}

std::string notCapturedText(const Line& line) {
  return std::format("line '{}' on channel {} is not captured", line.name, line.deviceChannel);
}

std::string problemText(const Problem& problem) {
  return problem.step ? std::format("step {}: {}", *problem.step + 1, problem.text) : problem.text;
}

}
