/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "duration.h"
#include "asked_items.h"

namespace bitoscope::trigger_row {

using LineId = uint32_t;

inline constexpr LineId kNoLine = UINT32_MAX;

struct Line {
  std::string name;
  uint32_t deviceChannel = 0;
  bool operator==(const Line&) const = default;
};

enum class Level { Low, High };

enum class EdgeKind { Rising, Falling, Either };

struct LineLevel {
  LineId line = 0;
  Level level = Level::Low;
  bool operator==(const LineLevel&) const = default;
};

struct LineEdge {
  LineId line = 0;
  EdgeKind kind = EdgeKind::Rising;
  bool operator==(const LineEdge&) const = default;
};

struct BusValue {
  std::vector<LineId> lines;
  uint32_t lowest = 0;
  uint32_t highest = 0;
  bool inverted = false;
  bool operator==(const BusValue&) const = default;
};

struct Pattern {
  std::vector<LineLevel> levels;
  std::optional<BusValue> value;
  bool operator==(const Pattern&) const = default;
};

enum class WidthRule { Shorter, Longer, Between, Outside };

struct Width {
  WidthRule rule = WidthRule::Shorter;
  Duration low;
  Duration high;
  bool operator==(const Width& other) const;
};

struct EdgeStep {
  std::vector<LineEdge> edges;
  std::optional<Duration> allWithin;
  Pattern other;
  int64_t readAtPicoseconds = 0;
  bool operator==(const EdgeStep&) const = default;
};

struct PulseStep {
  LineId line = 0;
  Level level = Level::Low;
  Width width;
  bool operator==(const PulseStep&) const = default;
};

struct IntervalStep {
  LineEdge edge;
  Width width;
  bool operator==(const IntervalStep&) const = default;
};

struct QuietStep {
  std::vector<LineId> lines;
  Duration time;
  bool operator==(const QuietStep&) const = default;
};

enum class PatternRule { Is, Entered, Left, Lasts, Lasted };

struct PatternStep {
  Pattern pattern;
  PatternRule rule = PatternRule::Is;
  Duration time;
  Width width;
  bool operator==(const PatternStep& other) const;
};

struct AfterPause {
  Duration pause;
  bool operator==(const AfterPause&) const = default;
};

struct AfterStepBefore {
  bool operator==(const AfterStepBefore&) const = default;
};

struct BetweenEdges {
  LineEdge edge;
  bool operator==(const BetweenEdges&) const = default;
};

struct WhileLevel {
  LineLevel level;
  bool operator==(const WhileLevel&) const = default;
};

enum class CountRule { Number, Fewer, More, Between, Outside };

struct EdgeCountStep {
  LineEdge edge;
  std::variant<AfterPause, AfterStepBefore, BetweenEdges, WhileLevel> counted;
  CountRule rule = CountRule::Number;
  uint32_t low = 0;
  uint32_t high = 0;
  bool operator==(const EdgeCountStep& other) const;
};

struct SetupHoldStep {
  LineEdge clock;
  std::vector<LineId> data;
  Duration setup;
  Duration hold;
  bool operator==(const SetupHoldStep&) const = default;
};

struct WaitStep {
  Duration time;
  bool operator==(const WaitStep&) const = default;
};

using DecoderId = uint32_t;

inline constexpr DecoderId kNoDecoder = UINT32_MAX;

struct DecodedStep {
  DecoderId decoder = 0;
  trigger_items::AskedItems items{};
  bool operator==(const DecodedStep&) const = default;
};

using PlainStep = std::variant<EdgeStep, PulseStep, IntervalStep, QuietStep, PatternStep, EdgeCountStep, SetupHoldStep,
                               WaitStep, DecodedStep>;

struct AnyOfStep {
  std::vector<PlainStep> parts;
  bool operator==(const AnyOfStep&) const = default;
};

enum class StepKind { Edge, Pulse, Interval, Quiet, Pattern, EdgeCount, SetupHold, Wait, Decoded, AnyOf };

inline constexpr std::array<StepKind, std::variant_size_v<PlainStep> + 1> kStepKinds{
    StepKind::Edge,      StepKind::Pulse,     StepKind::Interval, StepKind::Quiet,   StepKind::Pattern,
    StepKind::EdgeCount, StepKind::SetupHold, StepKind::Wait,     StepKind::Decoded, StepKind::AnyOf};

StepKind kindOf(const PlainStep& step);

struct Step {
  std::variant<PlainStep, AnyOfStep> kind;
  std::optional<Duration> atLeast;
  std::optional<Duration> atMost;
  std::vector<LineLevel> during;
  std::vector<LineEdge> without;
  bool operator==(const Step&) const = default;
};

std::vector<DecoderId> decodersIn(const Step& step);

struct DecoderLine {
  std::string channel;
  LineId line = 0;
  bool operator==(const DecoderLine&) const = default;
};

struct ReadOutput {
  DecoderId decoder = kNoDecoder;
  std::string output;
  bool operator==(const ReadOutput&) const = default;
};

struct RowDecoder {
  std::string name;
  std::string decoder;
  std::vector<DecoderLine> lines{};
  std::map<std::string, std::string> options{};
  std::map<std::string, ReadOutput> reads{};
  bool operator==(const RowDecoder&) const = default;
};

struct RowSpec {
  std::vector<Line> lines;
  std::vector<Step> steps;
  std::vector<RowDecoder> decoders{};
  bool operator==(const RowSpec&) const = default;
};

inline constexpr std::array<std::string_view, 3> kNoChannelNames{"decoder", "options", "inputs"};

inline constexpr size_t kMaxSteps = 8;
inline constexpr size_t kMostParts = 32;
inline constexpr size_t kMostLines = 32;
inline constexpr size_t kMostDecoders = 32;
inline constexpr uint32_t kMostDeviceChannel = 31;

struct Problem {
  std::optional<size_t> step;
  std::string text;
  std::optional<Line> notCaptured{};
};

std::string notCapturedText(const Line& line);

std::expected<void, Problem> checkSizes(const RowSpec& row);

std::expected<void, Problem> check(const RowSpec& row);

std::string problemText(const Problem& problem);

}
