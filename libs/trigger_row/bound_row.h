/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "item_rule.h"
#include "row_spec.h"
#include "vocabulary.h"

namespace bitoscope::trigger_row {

struct BoundWidth {
  WidthRule rule = WidthRule::Shorter;
  uint64_t minSamples = 0;
  uint64_t maxSamples = 0;
  uint64_t provenAfterSamples = 0;
};

struct BoundEdgeStep {
  std::vector<LineEdge> edges;
  std::optional<uint64_t> withinMaxSamples;
  Pattern other;
  int64_t readAtSamples = 0;
};

struct BoundPulseStep {
  LineId line = 0;
  Level level = Level::Low;
  BoundWidth width;
};

struct BoundIntervalStep {
  LineEdge edge;
  BoundWidth width;
};

struct BoundQuietStep {
  std::vector<LineId> lines;
  uint64_t quietSamples = 0;
};

struct BoundPatternStep {
  Pattern pattern;
  PatternRule rule = PatternRule::Is;
  uint64_t lastsSamples = 0;
  BoundWidth width;
};

struct BoundAfterPause {
  uint64_t pauseSamples = 0;
};

struct BoundEdgeCountStep {
  LineEdge edge;
  std::variant<BoundAfterPause, AfterStepBefore, BetweenEdges, WhileLevel> counted;
  CountRule rule = CountRule::Number;
  uint32_t low = 0;
  uint32_t high = 0;
};

struct BoundSetupHoldStep {
  LineEdge clock;
  std::vector<LineId> data;
  std::optional<uint64_t> setupMaxSamples;
  std::optional<uint64_t> holdMaxSamples;
};

struct BoundWaitStep {
  uint64_t waitSamples = 0;
};

struct BoundDecodedStep {
  uint32_t source = 0;
  trigger_items::ItemStepRule items;
  trigger_items::Vocabulary vocabulary;
};

using BoundPlainStep = std::variant<BoundEdgeStep, BoundPulseStep, BoundIntervalStep, BoundQuietStep, BoundPatternStep,
                                    BoundEdgeCountStep, BoundSetupHoldStep, BoundWaitStep, BoundDecodedStep>;

struct BoundAnyOfStep {
  std::vector<BoundPlainStep> parts;
};

struct BoundStep {
  std::variant<BoundPlainStep, BoundAnyOfStep> kind;
  std::optional<uint64_t> minSamples;
  std::optional<uint64_t> maxSamples;
  std::vector<LineLevel> during;
  std::vector<LineEdge> without;
};

struct BoundRead {
  std::string input;
  uint32_t from = 0;
  std::string output;
  bool operator==(const BoundRead&) const = default;
};

struct BoundDecoder {
  DecoderId decoder = 0;
  std::vector<uint32_t> places;
  std::vector<BoundRead> reads{};
};

struct BoundSource {
  DecoderId decoder = 0;
  std::string name;
  std::vector<uint32_t> places;
};

struct BoundRow {
  std::vector<uint32_t> places;
  std::vector<BoundStep> steps;
  std::vector<BoundSource> sources{};
  std::vector<BoundDecoder> decoders{};
  uint64_t rateMilliHz = 1;

  std::span<const uint32_t> lines() const { return places; }
};

std::vector<uint32_t> rowsLookedAt(const BoundRow& row, uint32_t source);

std::expected<BoundRow, Problem> bind(const RowSpec& row, std::span<const uint32_t> capturedDeviceChannels,
                                      uint64_t rateMilliHz,
                                      std::span<const trigger_items::Vocabulary> vocabularies = {});

}
