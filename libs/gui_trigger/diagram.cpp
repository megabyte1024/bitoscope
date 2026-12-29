/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram.h"

#include <algorithm>
#include <compare>
#include <cstdint>
#include <format>
#include <optional>
#include <utility>
#include <variant>

#include "decoded_sentence.h"
#include "duration_text.h"
#include "message_text.h"
#include "trigger_sentence.h"
#include "value_text.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger_sentence::beginningWords;
using trigger_sentence::busName;
using trigger_sentence::countText;
using trigger_sentence::decoderName;
using trigger_sentence::lineName;
using trigger_sentence::stepSummary;
using trigger_sentence::valueText;

namespace {

class Texts {
 public:
  explicit Texts(const i18n::Translator& translator) : translator_(translator) {}

  std::string arrow(ArrowRule rule, Duration time, Duration high) const {
    const std::string first = duration(time);
    const bool missing = time.picoseconds == 0;
    switch (rule) {
      case ArrowRule::Shorter:
      case ArrowRule::AtMost:
        return missing ? first : std::format("< {}", first);
      case ArrowRule::Longer:
      case ArrowRule::AtLeast:
        return missing ? first : std::format("> {}", first);
      case ArrowRule::Exactly:
        return first;
      case ArrowRule::Between:
        return missing && high.picoseconds == 0 ? first : trf("{0} to {1}", first, duration(high));
    }
    return {};
  }

  std::string noTimeCanPass(bool atOnce) const { return atOnce ? tr("only at once") : tr("never"); }

  std::string gap(const DiagramCell& cell) const {
    if (cell.shape == Shape::Never) return tr("never");
    std::string text = demanded(cell);
    if (cell.shape == Shape::NoEdge) return joined(text, tr("no edge"));
    if (cell.shape == Shape::NoRising) return joined(text, tr("no rising edge"));
    if (cell.shape == Shape::NoFalling) return joined(text, tr("no falling edge"));
    return text;
  }

  std::string column(const DiagramCell& cell) const {
    return cell.shape == Shape::Never ? tr("never") : demanded(cell);
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  static std::string duration(Duration time) {
    return time.picoseconds == 0 ? std::string("?") : trigger_file::durationText(time);
  }

  std::string joined(const std::string& one, const std::string& other) const {
    return one.empty() ? other : trf("{0}, {1}", one, other);
  }

  std::string value(const ValueChoice& choice) const {
    const std::string first = valueText(choice.first);
    switch (choice.rule) {
      case ValueRule::Is:
        return first;
      case ValueRule::IsNot:
        return trf("not {0}", first);
      case ValueRule::FromTo:
        return trf("{0} to {1}", first, valueText(choice.second));
      case ValueRule::NotFromTo:
        return trf("not {0} to {1}", first, valueText(choice.second));
      case ValueRule::Below:
        return trf("below {0}", first);
      case ValueRule::Above:
        return trf("above {0}", first);
    }
    return {};
  }

  std::string count(const CountedEdges& counted) const {
    const std::string times = countText(counted.rule, counted.low, counted.high, translator_);
    if (counted.edge == EdgeKind::Rising) return trf("rises {0}", times);
    return counted.edge == EdgeKind::Falling ? trf("falls {0}", times) : trf("changes {0}", times);
  }

  std::string demanded(const DiagramCell& cell) const {
    std::string text;
    for (const Demand& demand : cell.demands) {
      if (demand.value) text = joined(text, value(*demand.value));
      if (demand.count) text = joined(text, count(*demand.count));
    }
    return text;
  }

  const i18n::Translator& translator_;
};

class Drawer {
 public:
  Drawer(const RowSpec& row, const i18n::Translator& translator, std::span<const Lane> moreRows,
         std::span<const trigger_items::Vocabulary> vocabularies)
      : row_(row), translator_(translator), texts_(translator), moreRows_(moreRows), vocabularies_(vocabularies) {
    for (size_t i = 0; i < row.steps.size(); ++i) {
      drawings_.push_back(drawingOf(row, i));
      limits_.push_back(whileAndWithout(row.steps[i], i));
    }
  }

  Diagram diagram() {
    addRows();
    for (size_t i = 0; i < drawings_.size(); ++i) addStep(i);
    finishCells();
    return std::move(diagram_);
  }

 private:
  struct Order {
    std::optional<DecoderId> decoder;
    bool missing = false;
    uint32_t channel = 0;
    bool bus = false;
    auto operator<=>(const Order&) const = default;
  };

  bool isKnown(LineId line) const { return line < row_.lines.size(); }

  DiagramRow rowFor(const Stroke& stroke) const {
    DiagramRow row;
    if (stroke.decoder) {
      row.decoder = stroke.decoder;
      row.name = decoderRowName(*stroke.decoder);
    } else if (stroke.value) {
      row.bus = stroke.lines;
      row.name = busName(row_, stroke.lines, translator_);
    } else if (isKnown(stroke.lines[0])) {
      row.line = stroke.lines[0];
      row.name = lineName(row_, row.line);
      row.channel = row_.lines[row.line].deviceChannel;
    } else {
      row.missing = stroke.place;
      row.name = "?";
    }
    return row;
  }

  std::string decoderRowName(const DecoderRow& decoder) const {
    if (decoder.decoder >= row_.decoders.size()) return "?";
    std::string row = decoder.row.empty() ? std::string("?") : trigger_file::shownText(decoder.row);
    if (decoder.decoder < vocabularies_.size()) {
      const auto& rows = vocabularies_[decoder.decoder].rows;
      const auto named = std::ranges::find_if(
          rows, [&](const auto& one) { return trigger_items::sameName(one.name, decoder.row); });
      if (named != rows.end()) row = named->name;
    }
    return std::format("{} {}", decoderName(row_, decoder.decoder, vocabularies_), row);
  }

  bool isRowOf(const DiagramRow& row, const Stroke& stroke) const {
    if (stroke.decoder) {
      return row.decoder && row.decoder->decoder == stroke.decoder->decoder &&
             trigger_items::sameName(row.decoder->row, stroke.decoder->row);
    }
    if (row.decoder) return false;
    if (stroke.value) return !row.channel && !row.missing && row.bus == stroke.lines;
    if (isKnown(stroke.lines[0])) return row.line == stroke.lines[0];
    return row.missing == stroke.place;
  }

  size_t rowOf(const Stroke& stroke) const {
    const auto found =
        std::ranges::find_if(diagram_.rows, [&](const DiagramRow& row) { return isRowOf(row, stroke); });
    return static_cast<size_t>(found - diagram_.rows.begin());
  }

  Order orderOf(const DiagramRow& row) const {
    if (row.decoder) return {row.decoder->decoder, false, 0, false};
    if (row.channel) return {std::nullopt, false, *row.channel, false};
    Order order{std::nullopt, true, 0, true};
    for (const LineId line : row.bus) {
      if (!isKnown(line)) continue;
      const uint32_t channel = row_.lines[line].deviceChannel;
      order = {std::nullopt, false, order.missing ? channel : (std::min)(order.channel, channel), true};
    }
    return order;
  }

  void addRows() {
    const auto add = [&](const std::vector<Stroke>& strokes) {
      for (const Stroke& stroke : strokes) {
        if (rowOf(stroke) == diagram_.rows.size()) diagram_.rows.push_back(rowFor(stroke));
      }
    };
    for (size_t i = 0; i < drawings_.size(); ++i) {
      add(drawings_[i].strokes);
      add(limits_[i]);
    }
    for (const Lane& lane : moreRows_) {
      if (std::ranges::contains(diagram_.rows, std::optional(lane.channel), &DiagramRow::channel)) continue;
      DiagramRow& row = diagram_.rows.emplace_back();
      row.channel = lane.channel;
      row.name = lane.name.empty() ? std::format("D{}", lane.channel) : std::string(lane.name);
    }
    std::ranges::stable_sort(diagram_.rows, {}, [&](const DiagramRow& row) { return orderOf(row); });
    for (DiagramRow& row : diagram_.rows) row.cells.resize(1);
  }

  size_t addColumn(DiagramColumn column) {
    diagram_.columns.push_back(column);
    for (DiagramRow& row : diagram_.rows) row.cells.resize(row.cells.size() + 2);
    return diagram_.columns.size() - 1;
  }

  void demand(const Stroke& stroke, size_t cell, Shape shape, bool counts = false) {
    const bool counted = counts && stroke.count;
    if (shape == Shape::Any && !counted) return;
    DiagramCell& at = diagram_.rows[rowOf(stroke)].cells[cell];
    at.shape = at.shape & shape;
    at.demands.push_back({stroke.place, shape, stroke.value, counted ? stroke.count : std::nullopt});
  }

  void placeItems(const Stroke& stroke, size_t column) {
    if (!stroke.decoder) return;
    const auto& asked = std::get<DecodedStep>(*plainAt(row_, stroke.place.step)).items;
    const DecoderId id = stroke.decoder->decoder;
    const bool described = id < vocabularies_.size() && !vocabularies_[id].rows.empty();
    DiagramRow& row = diagram_.rows[rowOf(stroke)];
    row.cells[gapCell(column)].text = beginningWords(asked, translator_);
    row.cells[columnCell(column)].items = chipsOf(asked, described ? &vocabularies_[id] : nullptr, translator_);
    row.cells[columnCell(column)].demands.push_back({stroke.place, Shape::Any, std::nullopt, std::nullopt});
  }

  void addArrow(size_t from, size_t to, StepPlace place, const DrawnTime& time) {
    diagram_.arrows.push_back({from, to, place, time.role, time.highRole, time.rule, time.time, time.high,
                               texts_.arrow(time.rule, time.time, time.high)});
  }

  Shape shapeAt(const std::vector<Stroke>& strokes, size_t row, Shape Stroke::* where) const {
    Shape shape = Shape::Any;
    for (const Stroke& stroke : strokes) {
      if (rowOf(stroke) == row) shape = shape & stroke.*where;
    }
    return shape;
  }

  struct Beginnings {
    bool withStepBefore = true;
    bool later = true;
  };

  Beginnings beginningsOf(size_t step, size_t before) const {
    const StepDrawing& drawing = drawings_[step];
    const auto canFollow = [](Shape one, Shape gap, Shape other) {
      return nextToEachOther(one, other) || timeCanPass(one, gap, other);
    };
    Beginnings possible;
    for (const Stroke& stroke : drawing.strokes) {
      if (stroke.value) continue;
      const size_t row = rowOf(stroke);
      const Shape limit = shapeAt(limits_[step], row, &Stroke::between);
      const Shape begin = shapeAt(drawing.strokes, row, &Stroke::begin);
      const Shape between = shapeAt(drawing.strokes, row, &Stroke::between) & limit;
      const Shape end = shapeAt(drawing.strokes, row, &Stroke::end) & limit;
      const auto canEnd = [&](Shape from) {
        const bool atOnce = drawing.endMayBeBeginning && (from & end) != Shape::Never;
        return from != Shape::Never && (atOnce || canFollow(from, between, end));
      };
      const Shape there = diagram_.rows[row].cells[columnCell(before)].shape;
      possible.withStepBefore = possible.withStepBefore && canEnd(there & begin);
      possible.later = possible.later && canFollow(there, limit, begin & limit) && canEnd(begin & limit);
    }
    return possible;
  }

  static bool mayBeSameEdge(Shape one, Shape other) {
    return isEdge(one) && isEdge(other) && (one & other) != Shape::Never;
  }

  bool drawingWouldMislead(size_t step, std::optional<size_t> before) const {
    const StepDrawing& drawing = drawings_[step];
    return std::ranges::any_of(drawing.strokes, [&](const Stroke& stroke) {
      const size_t row = rowOf(stroke);
      const Shape begin = shapeAt(drawing.strokes, row, &Stroke::begin);
      const Shape end = shapeAt(drawing.strokes, row, &Stroke::end);
      if (drawing.endMayBeBeginning && mayBeSameEdge(begin, end)) return true;
      if (!before || !isEdge(begin)) return false;
      const bool otherEdgeWithStepBefore = (begin & shapeAt(limits_[step], row, &Stroke::begin)) != begin;
      return otherEdgeWithStepBefore ||
             mayBeSameEdge(diagram_.rows[row].cells[columnCell(*before)].shape, begin);
    });
  }

  bool valuesWouldMeet(size_t step, size_t before) const {
    return std::ranges::any_of(drawings_[step].strokes, [&](const Stroke& stroke) {
      const DiagramCell& there = diagram_.rows[rowOf(stroke)].cells[columnCell(before)];
      return stroke.value && stroke.begin != Shape::Any && !there.demands.empty();
    });
  }

  void addStep(size_t step) {
    const StepDrawing& drawing = drawings_[step];
    const std::optional<DrawnTime> limit = limitOf(row_.steps[step]);
    std::optional<size_t> before;
    if (!diagram_.columns.empty()) before = diagram_.columns.size() - 1;
    if (!before && (limit || drawing.measuresFromStepBefore)) {
      before = addColumn({ColumnKind::Run, step, false});
    }
    bool ownBeginning = drawing.beginning != StepBeginning::StepBefore;
    bool block = !drawing.exact;
    if (!block && ownBeginning) {
      const Beginnings possible = before ? beginningsOf(step, *before) : Beginnings{};
      if (possible.withStepBefore && !possible.later) {
        ownBeginning = false;
        block = valuesWouldMeet(step, *before);
      } else {
        block = drawingWouldMislead(step, possible.withStepBefore ? before : std::nullopt);
      }
    }
    if (block) {
      addBlock(step, before);
    } else {
      addDrawing(step, before, ownBeginning);
    }
    if (limit) addArrow(*before, diagram_.columns.size() - 1, {step}, *limit);
  }

  void addLimits(size_t step, size_t cell) {
    for (const Stroke& stroke : limits_[step]) demand(stroke, cell, stroke.between);
  }

  void addBlock(size_t step, std::optional<size_t> before) {
    const size_t column = addColumn({ColumnKind::Step, step, false});
    if (before) addLimits(step, gapCell(column));
    addLimits(step, columnCell(column));
    DiagramBlock block{column, step, {}, stepSummary(row_, step, translator_, vocabularies_)};
    for (const Stroke& stroke : drawings_[step].strokes) {
      const size_t row = rowOf(stroke);
      if (!std::ranges::contains(block.rows, row)) block.rows.push_back(row);
    }
    std::ranges::sort(block.rows);
    diagram_.blocks.push_back(std::move(block));
  }

  void addDrawing(size_t step, std::optional<size_t> before, bool ownBeginning) {
    const StepDrawing& drawing = drawings_[step];
    std::optional<size_t> from = before;
    if (ownBeginning) {
      const bool earliest = drawing.beginning == StepBeginning::EarliestPossible;
      from = addColumn({earliest ? ColumnKind::EarliestBegin : ColumnKind::Begin, step, before.has_value()});
      if (before) {
        addLimits(step, gapCell(*from));
        addLimits(step, columnCell(*from));
      }
    }
    if (from) {
      for (const Stroke& stroke : drawing.strokes) demand(stroke, columnCell(*from), stroke.begin);
    }
    const size_t end = addColumn({ColumnKind::Step, step, ownBeginning && drawing.endMayBeBeginning});
    if (from) {
      constexpr bool counts = true;
      for (const Stroke& stroke : drawing.strokes) demand(stroke, gapCell(end), stroke.between, counts);
      addLimits(step, gapCell(end));
    }
    for (const Stroke& stroke : drawing.strokes) {
      demand(stroke, columnCell(end), stroke.end);
      placeItems(stroke, end);
    }
    addLimits(step, columnCell(end));
    if (drawing.time) addArrow(*from, end, drawing.place, *drawing.time);
  }

  static uint64_t edgesNeededIn(const DiagramCell& gap, Shape after) {
    uint64_t needed = 0;
    for (const Demand& demand : gap.demands) {
      if (!demand.count || demand.count->rule == CountRule::Fewer) continue;
      const uint64_t least = uint64_t{demand.count->low} + (demand.count->rule == CountRule::More ? 1 : 0);
      const bool lastIsAfterGap = (after & edgeShape(demand.count->edge)) != Shape::Never;
      needed = least - (lastIsAfterGap && least > 0 ? 1 : 0);
    }
    return needed;
  }

  static bool countedEdgesFit(const DiagramCell& gap) {
    return std::ranges::all_of(gap.demands, [&](const Demand& demand) {
      return !demand.count || (gap.shape & edgeShape(demand.count->edge)) != Shape::Never;
    });
  }

  void finishGap(DiagramRow& row, size_t column) {
    DiagramCell& gap = row.cells[gapCell(column)];
    const Shape before = row.cells[columnCell(column - 1)].shape;
    const Shape after = row.cells[columnCell(column)].shape;
    const bool columnsArePossible = before != Shape::Never && after != Shape::Never;
    const uint64_t edges = edgesNeededIn(gap, after);
    const bool canPass = timeCanPass(before, gap.shape, after) && (edges == 0 || countedEdgesFit(gap));
    if (columnsArePossible && !canPass) {
      gap.shape = Shape::Never;
      gap.text = texts_.noTimeCanPass(edges == 0 && nextToEachOther(before, after));
    } else if (!gap.demands.empty()) {
      gap.text = texts_.gap(gap);
    }
  }

  void finishCells() {
    for (DiagramRow& row : diagram_.rows) {
      if (row.decoder) continue;
      for (size_t column = 0; column < diagram_.columns.size(); ++column) {
        DiagramCell& cell = row.cells[columnCell(column)];
        cell.text = texts_.column(cell);
        if (column > 0) finishGap(row, column);
      }
    }
  }

  const RowSpec& row_;
  const i18n::Translator& translator_;
  Texts texts_;
  std::span<const Lane> moreRows_;
  std::span<const trigger_items::Vocabulary> vocabularies_;
  std::vector<StepDrawing> drawings_;
  std::vector<std::vector<Stroke>> limits_;
  Diagram diagram_;
};

}

Diagram diagramOf(const RowSpec& row, const i18n::Translator& translator, std::span<const Lane> moreRows,
                  std::span<const trigger_items::Vocabulary> vocabularies) {
  return Drawer(row, translator, moreRows, vocabularies).diagram();
}

}
