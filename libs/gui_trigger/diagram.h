/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "asked_text.h"
#include "diagram_shape.h"
#include "step_drawing.h"
#include "translator.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

enum class ColumnKind { Run, Begin, EarliestBegin, Step };

struct DiagramColumn {
  ColumnKind kind = ColumnKind::Step;
  size_t step = 0;
  bool mayBeColumnBefore = false;
  bool operator==(const DiagramColumn&) const = default;
};

struct Demand {
  LinePlace place;
  Shape shape = Shape::Any;
  std::optional<ValueChoice> value;
  std::optional<CountedEdges> count;
  bool operator==(const Demand&) const = default;
};

struct DiagramCell {
  Shape shape = Shape::Any;
  std::string text;
  std::vector<Demand> demands;
  std::vector<ItemChip> items;
  bool operator==(const DiagramCell&) const = default;
};

struct DiagramRow {
  trigger_row::LineId line = trigger_row::kNoLine;
  std::vector<trigger_row::LineId> bus;
  std::optional<DecoderRow> decoder;
  std::optional<LinePlace> missing;
  std::string name;
  std::optional<uint32_t> channel;
  std::vector<DiagramCell> cells;
  bool operator==(const DiagramRow&) const = default;
};

struct DiagramArrow {
  size_t from = 0;
  size_t to = 0;
  StepPlace place;
  TimeRole role = TimeRole::Main;
  std::optional<TimeRole> highRole;
  ArrowRule rule = ArrowRule::Exactly;
  trigger_row::Duration time;
  trigger_row::Duration high;
  std::string text;
  bool operator==(const DiagramArrow&) const = default;
};

struct DiagramBlock {
  size_t column = 0;
  size_t step = 0;
  std::vector<size_t> rows;
  std::string text;
  bool operator==(const DiagramBlock&) const = default;
};

struct Diagram {
  std::vector<DiagramColumn> columns;
  std::vector<DiagramRow> rows;
  std::vector<DiagramArrow> arrows;
  std::vector<DiagramBlock> blocks;
  bool operator==(const Diagram&) const = default;
};

constexpr size_t gapCell(size_t column) { return 2 * column; }
constexpr size_t columnCell(size_t column) { return 2 * column + 1; }

Diagram diagramOf(const trigger_row::RowSpec& row, const i18n::Translator& translator,
                  std::span<const Lane> moreRows = {},
                  std::span<const trigger_items::Vocabulary> vocabularies = {});

}
