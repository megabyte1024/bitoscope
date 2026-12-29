/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_layout.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numeric>
#include <span>
#include <utility>

namespace bitoscope::gui_trigger {

namespace {

constexpr float kFirstGapEm = 4.0f;
constexpr float kGapEm = 5.0f;
constexpr float kLastGapEm = 6.5f;
constexpr float kKeptGapEm = 2.2f;
constexpr float kFreeGapEm = 16.0f;
constexpr float kMostFirstGapEm = 7.0f;
constexpr float kMostGapEm = 16.0f;
constexpr float kMostLastGapEm = 9.0f;
constexpr float kMostBlockTextEm = 16.0f;
constexpr float kTextPadEm = 1.4f;
constexpr float kLabelPadEm = 1.1f;
constexpr float kArrowEndsEm = 2.2f;
constexpr float kLeastLabelEm = 2.6f;
constexpr float kBetweenCountsEm = 1.6f;
constexpr float kItemPadEm = 1.0f;
constexpr float kLeastItemEm = 1.9f;
constexpr float kBetweenItemsEm = 0.15f;
constexpr float kMostItemsEm = 48.0f;
constexpr float kMostItemsInNarrowPaneEm = 18.0f;
constexpr float kRounding = 1.0f;

constexpr float kBandEm = 2.0f;
constexpr float kLeastPitchEm = 3.0f;
constexpr float kMostPitchEm = 4.4f;
constexpr float kLevelZone = 0.3f;
constexpr float kEdgeReachEm = 0.7f;
constexpr float kLevelReachEm = 0.5f;
constexpr float kNumberReachEm = 0.9f;
constexpr float kStubEm = 1.7f;
constexpr float kMostStubShare = 0.4f;

class Placer {
 public:
  Placer(const Diagram& diagram, const DiagramMeasures& measures) : diagram_(diagram), measures_(measures) {
    layout_.em = measures.em;
    layout_.rowPitch = measures.rowPitch;
  }

  DiagramLayout layout() {
    findTimes();
    placeEdges();
    placeTimes();
    placeNumbers();
    placeBlocks();
    placeItems();
    for (size_t row = 0; row < diagram_.rows.size(); ++row) placeRow(row);
    return std::move(layout_);
  }

 private:
  size_t columns() const { return diagram_.columns.size(); }
  float em(float times) const { return times * measures_.em; }
  float textWidth(std::string_view text) const { return text.empty() ? 0.0f : measures_.textWidth(text); }

  const std::string& textOf(const PlacedTime& time) const {
    return time.arrow ? diagram_.arrows[*time.arrow].text : measures_.anyTime;
  }

  struct Reach {
    size_t from = 0;
    size_t to = 0;
  };

  static bool isFree(const std::vector<Reach>& level, const Reach& reach) {
    return std::ranges::all_of(
        level, [&](const Reach& other) { return other.to <= reach.from || reach.to <= other.from; });
  }

  static std::optional<Reach> freePartOf(const std::vector<Reach>& level, const Reach& reach) {
    std::optional<Reach> widest;
    for (size_t from = reach.from; from < reach.to; ++from) {
      size_t to = from;
      while (to < reach.to && isFree(level, {from, to + 1})) ++to;
      if (to > from && (!widest || to - from > widest->to - widest->from)) widest = Reach{from, to};
    }
    return widest;
  }

  float itemWidth(const ItemChip& chip) const {
    return (std::max)(em(kLeastItemEm), textWidth(chip.text) + em(kItemPadEm)) + em(kBetweenItemsEm);
  }

  float itemsWidth(const std::vector<ItemChip>& chips) const {
    float width = 0.0f;
    for (const ItemChip& chip : chips) width += itemWidth(chip);
    return width;
  }

  std::vector<ItemChip> folded(const std::vector<ItemChip>& chips, float room) const {
    return foldedChips(chips, room, [&](const ItemChip& chip) { return itemWidth(chip); });
  }

  float beginningWidth(const DiagramCell& gap) const {
    return gap.text.empty() ? 0.0f : textWidth(gap.text) + em(kTextPadEm);
  }

  void placeItems() {
    for (size_t row = 0; row < diagram_.rows.size(); ++row) {
      for (size_t column = 0; column < columns(); ++column) {
        const std::vector<DiagramCell>& cells = diagram_.rows[row].cells;
        const std::vector<ItemChip>& chips = cells[columnCell(column)].items;
        if (chips.empty()) continue;
        const Span gap = layout_.gap(column);
        const float room = gap.width() - (std::min)(beginningWidth(cells[gapCell(column)]), gap.width() / 2);
        std::vector<ItemChip> shown = folded(chips, (std::min)(room + kRounding, em(mostItems_)));
        float left = gap.right - itemsWidth(shown);
        if (left < gap.right - room - kRounding) {
          ItemChip all;
          all.wrong = std::ranges::contains(shown, true, &ItemChip::wrong);
          for (const ItemChip& chip : shown) all.text += std::format("{}{}", all.text.empty() ? "" : " ", chip.text);
          shown = {std::move(all)};
          left = gap.right - room;
        }
        PlacedItems placed{row, column, {}};
        for (size_t i = 0; i < shown.size(); ++i) {
          const bool last = i + 1 == shown.size();
          const float right = last ? gap.right : left + itemWidth(shown[i]) - em(kBetweenItemsEm);
          const float width = itemWidth(shown[i]);
          placed.items.push_back({{left, right}, std::move(shown[i])});
          left += width;
        }
        layout_.items.push_back(std::move(placed));
      }
    }
  }

  void placeDecoderRow(size_t row) {
    const float top = static_cast<float>(row) * layout_.rowPitch;
    const auto add = [&](size_t cell, float left, float right) {
      if (right <= left) return;
      layout_.places.push_back(
          {Strip::Rows, {left, top, right, top + layout_.rowPitch}, CellHit{row, cell, PointerHeight::Middle}});
    };
    for (size_t gap = 0; gap <= columns(); ++gap) {
      if (inBlock(row, gapCell(gap))) continue;
      const Span across = layout_.gap(gap);
      const PlacedItems* items = gap < columns() ? layout_.itemsAt(row, gap) : nullptr;
      add(gapCell(gap), across.left, items != nullptr ? items->left() : across.right);
      if (items != nullptr) add(columnCell(gap), items->left(), across.right);
    }
  }

  void findTimes() {
    std::vector<bool> limited(columns() + 1, false);
    for (size_t i = 0; i < diagram_.arrows.size(); ++i) {
      const DiagramArrow& arrow = diagram_.arrows[i];
      PlacedTime& time = layout_.times.emplace_back();
      time.arrow = i;
      time.step = arrow.place.step;
      reaches_.push_back({arrow.from, arrow.to});
      if (arrow.role == TimeRole::Within || arrow.role == TimeRole::NotBefore) limited[arrow.place.step] = true;
    }
    std::optional<size_t> before;
    for (size_t column = 0; column < columns(); ++column) {
      const DiagramColumn& there = diagram_.columns[column];
      if (there.kind != ColumnKind::Step) continue;
      if (before && !limited[there.step]) {
        layout_.times.emplace_back().step = there.step;
        reaches_.push_back({*before, column});
      }
      before = column;
    }
    std::vector<size_t> order(layout_.times.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, {}, [&](size_t i) {
      return std::pair(!layout_.times[i].arrow, reaches_[i].to - reaches_[i].from);
    });
    std::vector<std::vector<Reach>> levels;
    for (const size_t i : order) {
      size_t level = 0;
      while (level < levels.size() && !isFree(levels[level], reaches_[i])) ++level;
      if (level == levels.size() && !layout_.times[i].arrow) {
        for (size_t other = 0; other < levels.size() && level == levels.size(); ++other) {
          const std::optional<Reach> part = freePartOf(levels[other], reaches_[i]);
          if (!part) continue;
          reaches_[i] = *part;
          level = other;
        }
      }
      layout_.times[i].level = level;
      if (level == levels.size()) levels.emplace_back();
      levels[level].push_back(reaches_[i]);
    }
    layout_.timeLevels = (std::max)(size_t{1}, levels.size());
  }

  float labelWidth(const PlacedTime& time) const {
    return (std::max)(em(kLeastLabelEm), textWidth(textOf(time)) + em(kLabelPadEm));
  }

  std::vector<float> leastGaps(bool keeps) const {
    std::vector<float> least(columns() + 1, em(keeps ? kKeptGapEm : kGapEm));
    if (columns() == 0) return {em(kFreeGapEm)};
    if (!keeps) least.front() = em(kFirstGapEm);
    least.back() = em(kLastGapEm);
    const auto atLeast = [&](size_t gap, float width) { least[gap] = (std::max)(least[gap], width); };
    for (const DiagramRow& row : diagram_.rows) {
      for (size_t column = 0; column < columns(); ++column) {
        const std::vector<ItemChip>& chips = row.cells[columnCell(column)].items;
        if (chips.empty()) continue;
        const float beside = (std::max)(beginningWidth(row.cells[gapCell(column)]), em(kTextPadEm));
        atLeast(column, itemsWidth(folded(chips, em(mostItems_))) + beside);
      }
      if (row.decoder) continue;
      for (size_t cell = 0; cell < row.cells.size(); ++cell) {
        if (row.cells[cell].text.empty()) continue;
        const Shape shape = row.cells[cell].shape;
        const bool besideEdges = shape == Shape::NoRising || shape == Shape::NoFalling;
        const float width = textWidth(row.cells[cell].text) + em(kTextPadEm + (besideEdges ? 2 * kStubEm : 0.0f));
        const size_t gap = cell / 2;
        atLeast(gap, width);
        if (cell % 2 != 0) atLeast(gap + 1, width);
      }
    }
    for (const DiagramBlock& block : diagram_.blocks) {
      atLeast(block.column, (std::min)(textWidth(block.text), em(kMostBlockTextEm)) + em(kTextPadEm));
    }
    const auto widen = [&](size_t from, size_t to, float width) {
      float now = 0.0f;
      for (size_t gap = from; gap <= to; ++gap) now += least[gap];
      const float more = (std::max)(0.0f, width - now) / static_cast<float>(to - from + 1);
      for (size_t gap = from; gap <= to; ++gap) least[gap] += more;
    };
    std::vector<size_t> order(layout_.times.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, {}, [&](size_t i) { return reaches_[i].to - reaches_[i].from; });
    for (const size_t i : order) {
      if (keeps && !layout_.times[i].arrow) continue;
      widen(reaches_[i].from + 1, reaches_[i].to, labelWidth(layout_.times[i]) + em(kArrowEndsEm));
    }
    std::optional<size_t> before;
    for (size_t column = 0; column < columns(); ++column) {
      const DiagramColumn& there = diagram_.columns[column];
      if (there.kind != ColumnKind::Step || there.step >= measures_.counts.size()) continue;
      const float half = textWidth(measures_.counts[there.step]) / 2 + em(kBetweenCountsEm) / 2;
      const float left = before ? textWidth(measures_.counts[diagram_.columns[*before].step]) / 2 : 0.0f;
      widen(before ? *before + 1 : 0, column, left + half + em(kBetweenCountsEm) / 2);
      before = column;
      if (column + 1 == columns()) atLeast(columns(), half);
    }
    return least;
  }

  void shareRoom(std::vector<float>& gaps) const {
    std::vector<float> most(gaps.size(), em(kMostGapEm));
    most.front() = em(kMostFirstGapEm);
    most.back() = em(kMostLastGapEm);
    for (const DiagramBlock& block : diagram_.blocks) most[block.column] += em(kMostBlockTextEm) / 2;
    float left = measures_.width;
    for (const float gap : gaps) left -= gap;
    constexpr float kNothing = 0.01f;
    while (left > kNothing) {
      size_t open = 0;
      for (size_t i = 0; i < gaps.size(); ++i) open += gaps[i] < most[i] ? 1 : 0;
      if (open == 0) return;
      const float share = left / static_cast<float>(open);
      for (size_t i = 0; i < gaps.size(); ++i) {
        if (gaps[i] >= most[i]) continue;
        const float more = (std::min)(share, most[i] - gaps[i]);
        gaps[i] += more;
        left -= more;
      }
    }
  }

  void placeEdges() {
    const bool keeps = measures_.keep != KeepEdges::No && measures_.edges.size() == columns() + 1;
    if (keeps && measures_.keep == KeepEdges::Exactly) {
      layout_.edges = measures_.edges;
      return;
    }
    std::vector<float> gaps = leastGaps(keeps);
    if (std::accumulate(gaps.begin(), gaps.end(), 0.0f) > measures_.width) {
      mostItems_ = kMostItemsInNarrowPaneEm;
      gaps = leastGaps(keeps);
    }
    if (!keeps && columns() > 0) shareRoom(gaps);
    float left = 0.0f;
    for (size_t i = 0; i < gaps.size(); ++i) {
      left += gaps[i];
      if (keeps) left = (std::max)(left, measures_.edges[i]);
      layout_.edges.push_back(std::round(left));
    }
  }

  void placeTimes() {
    for (size_t i = 0; i < layout_.times.size(); ++i) {
      PlacedTime& time = layout_.times[i];
      time.span = {layout_.column(reaches_[i].from), layout_.column(reaches_[i].to)};
      const float half = (std::min)(labelWidth(time), time.span.width()) / 2;
      time.label = {time.span.middle() - half, time.span.middle() + half};
      const float top = static_cast<float>(time.level) * em(kTimeLevelEm);
      const DiagramHit hit = time.arrow ? DiagramHit(ArrowHit{*time.arrow}) : DiagramHit(NoLimitHit{time.step});
      layout_.places.push_back({Strip::Times, {time.span.left, top, time.span.right, top + em(kTimeLevelEm)}, hit});
    }
  }

  void placeNumbers() {
    for (size_t column = 0; column < columns(); ++column) {
      if (diagram_.columns[column].kind != ColumnKind::Step) continue;
      const float x = layout_.column(column);
      layout_.places.push_back({Strip::Numbers,
                                {x - em(kNumberReachEm), 0.0f, x + em(kNumberReachEm), em(kNumberStripEm)},
                                StepHit{diagram_.columns[column].step}});
    }
  }

  void placeBlocks() {
    for (size_t i = 0; i < diagram_.blocks.size(); ++i) {
      const DiagramBlock& block = diagram_.blocks[i];
      const Span gap = layout_.gap(block.column);
      std::vector<std::pair<size_t, size_t>> runs;
      for (const size_t row : block.rows) {
        if (!runs.empty() && runs.back().second == row) {
          ++runs.back().second;
        } else {
          runs.emplace_back(row, row + 1);
        }
      }
      if (runs.empty()) runs.emplace_back(0, (std::max)(size_t{1}, diagram_.rows.size()));
      for (const auto& [first, end] : runs) {
        const Area area{gap.left, static_cast<float>(first) * layout_.rowPitch, gap.right,
                        static_cast<float>(end) * layout_.rowPitch};
        layout_.blocks.push_back({i, area});
        layout_.places.push_back({Strip::Rows, area, BlockHit{i}});
      }
    }
  }

  bool inBlock(size_t row, size_t cell) const {
    return std::ranges::any_of(diagram_.blocks, [&](const DiagramBlock& block) {
      return block.column == cell / 2 && (block.rows.empty() || std::ranges::contains(block.rows, row));
    });
  }

  void placeRow(size_t row) {
    if (diagram_.rows[row].decoder) {
      placeDecoderRow(row);
      return;
    }
    const float top = static_cast<float>(row) * layout_.rowPitch;
    const float bottom = top + layout_.rowPitch;
    const Span band = layout_.band(row);
    const float lowZone = band.right - band.width() * kLevelZone;
    const float highZone = band.left + band.width() * kLevelZone;
    const std::vector<DiagramCell>& cells = diagram_.rows[row].cells;
    const auto add = [&](size_t cell, Span across, float from, float to, PointerHeight height) {
      layout_.places.push_back({Strip::Rows, {across.left, from, across.right, to}, CellHit{row, cell, height}});
    };
    struct Reaching {
      float drawn = 0.0f;
      float level = 0.0f;
    };
    const auto reachOf = [&](size_t column) {
      const size_t cell = columnCell(column);
      if (inBlock(row, cell)) return Reaching{};
      if (cells[cell].demands.empty()) return Reaching{0.0f, em(kLevelReachEm)};
      return Reaching{em(kEdgeReachEm), em(kEdgeReachEm)};
    };
    for (size_t gap = 0; gap <= columns(); ++gap) {
      const Span across = layout_.gap(gap);
      if (!inBlock(row, gapCell(gap))) {
        const Reaching left = gap > 0 ? reachOf(gap - 1) : Reaching{};
        const Reaching right = gap < columns() ? reachOf(gap) : Reaching{};
        const Span levels{across.left + left.level, across.right - right.level};
        const Span middle{across.left + left.drawn, across.right - right.drawn};
        add(gapCell(gap), levels, top, highZone, PointerHeight::Top);
        add(gapCell(gap), middle, highZone, lowZone, PointerHeight::Middle);
        add(gapCell(gap), levels, lowZone, bottom, PointerHeight::Bottom);
      }
      if (gap == columns() || inBlock(row, columnCell(gap))) continue;
      const DiagramCell& there = cells[columnCell(gap)];
      const Reaching reach = reachOf(gap);
      const bool rightIsBlock = inBlock(row, gapCell(gap + 1));
      const Span around{across.right - reach.level, across.right + (rightIsBlock ? 0.0f : reach.level)};
      if (std::ranges::any_of(there.demands, [](const Demand& demand) { return isEdge(demand.shape); })) {
        add(columnCell(gap), around, top, bottom, PointerHeight::Middle);
        continue;
      }
      add(columnCell(gap), around, top, highZone, PointerHeight::Top);
      if (!there.demands.empty()) add(columnCell(gap), around, highZone, lowZone, PointerHeight::Middle);
      add(columnCell(gap), around, lowZone, bottom, PointerHeight::Bottom);
    }
  }

  const Diagram& diagram_;
  const DiagramMeasures& measures_;
  std::vector<Reach> reaches_;
  float mostItems_ = kMostItemsEm;
  DiagramLayout layout_;
};

}

Span DiagramLayout::band(size_t row) const {
  const float height = em * kBandEm;
  const float top = std::round(static_cast<float>(row) * rowPitch + (rowPitch - height) / 2);
  return {top, std::round(top + height)};
}

const PlacedItems* DiagramLayout::itemsAt(size_t row, size_t column) const {
  const auto found = std::ranges::find_if(
      items, [&](const PlacedItems& placed) { return placed.row == row && placed.column == column; });
  return found == items.end() ? nullptr : &*found;
}

float DiagramLayout::stubBefore(size_t column) const {
  return std::round((std::min)(em * kStubEm, gap(column).width() * kMostStubShare));
}

float DiagramLayout::stubAfter(size_t column) const {
  return std::round((std::min)(em * kStubEm, gap(column + 1).width() * kMostStubShare));
}

float rowPitchFor(float height, size_t rows, float em) {
  const float share = height / static_cast<float>((std::max)(size_t{1}, rows));
  return std::floor(std::clamp(share, em * kLeastPitchEm, em * kMostPitchEm));
}

DiagramLayout layoutOf(const Diagram& diagram, const DiagramMeasures& measures) {
  return Placer(diagram, measures).layout();
}

std::optional<size_t> placeAt(const DiagramLayout& layout, Strip strip, float x, float y) {
  for (size_t i = 0; i < layout.places.size(); ++i) {
    if (layout.places[i].strip == strip && layout.places[i].area.contains(x, y)) return i;
  }
  return std::nullopt;
}

std::optional<DiagramHit> dropAt(const DiagramLayout& layout, const Diagram& diagram, Strip strip, float x, float y,
                                 const std::optional<DiagramHit>& from) {
  const auto* start = from ? std::get_if<CellHit>(&*from) : nullptr;
  const bool drawsLine = start != nullptr && start->cell % 2 == 0;
  const auto place = placeAt(layout, strip, x, y);
  if (place && strip != Strip::Times && !drawsLine) return layout.places[*place].hit;
  if (diagram.rows.empty() || x < 0.0f || x >= layout.width()) return std::nullopt;
  const auto gap = static_cast<size_t>(std::ranges::upper_bound(layout.edges, x) - layout.edges.begin());
  const size_t last = diagram.rows.size() - 1;
  size_t row = strip == Strip::Times ? last : 0;
  if (strip == Strip::Rows && y > 0.0f) row = (std::min)(last, static_cast<size_t>(y / layout.rowPitch));
  return CellHit{row, gapCell(gap), PointerHeight::Middle};
}

}
