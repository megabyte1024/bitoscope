/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "duration.h"
#include "row_search.h"
#include "row_spec.h"
#include "translator.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

inline constexpr uint64_t kMostCountedEdges = 1'000;

struct SignalLine {
  uint32_t place = 0;
  uint32_t channel = 0;
  std::string name;
  bool operator==(const SignalLine&) const = default;
};

struct TakeRefusal {
  enum class Reason { NoLine, NoEdge, TooManySteps, NothingHere, EdgesTooClose, NotRead, NotFound, Stopped };
  Reason reason = Reason::NoEdge;
  uint64_t edges = 0;
  std::string detail;
};

std::string takeRefusalText(const TakeRefusal& refusal, const i18n::Translator& translator);

struct TakenRow {
  trigger_row::RowSpec row;
  uint64_t firstSample = 0;
  uint64_t matchSample = 0;
};

using Taken = std::expected<TakenRow, TakeRefusal>;

struct SignalPlace {
  SignalLine line;
  uint64_t sample = 0;
  uint64_t nearFirst = 0;
  uint64_t nearLast = 0;
  uint64_t viewFirst = 0;
  uint64_t viewEnd = 0;
};

Taken triggerOnPlace(const trigger_row::LineSource& source, const SignalPlace& place, uint64_t rateMilliHz,
                     const std::stop_token& stop);

struct FoundEdge {
  uint64_t sample = 0;
  bool rising = false;
  bool operator==(const FoundEdge&) const = default;
};

struct LineInPiece {
  uint64_t edgeCount = 0;
  bool highAtStart = false;
  std::vector<FoundEdge> edges;
};

struct SignalPiece {
  uint64_t first = 0;
  uint64_t last = 0;
  std::vector<LineInPiece> lines;
};

std::expected<SignalPiece, TakeRefusal> edgesInPiece(const trigger_row::LineSource& source,
                                                     std::span<const uint32_t> places, uint64_t first, uint64_t last,
                                                     const std::function<void(uint64_t samplesDone)>& progress,
                                                     const std::stop_token& stop);

struct PieceChoice {
  std::vector<bool> lines;
  bool withLevels = false;
  bool operator==(const PieceChoice&) const = default;
};

std::vector<bool> chosenAtFirst(std::span<const LineInPiece> lines);

Taken triggerFromPiece(const SignalPiece& piece, std::span<const SignalLine> lines, const PieceChoice& choice,
                       uint64_t rateMilliHz);

Taken foundWhereTaken(Taken taken, const trigger_row::LineSource& source, std::span<const uint32_t> channels,
                      uint64_t rateMilliHz, const std::stop_token& stop);

trigger_row::DecoderId bringDecoder(trigger_row::RowSpec& row, const trigger_row::RowSpec& from,
                                    trigger_row::DecoderId decoder);

bool addTakenSteps(trigger_file::TriggerFile& trigger, const trigger_row::RowSpec& taken);

}
