/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_ink.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace bitoscope::gui_trigger {

namespace {

constexpr float kHighLine = 0.0f;
constexpr float kLowLine = 1.0f;
constexpr float kPieceEm = 0.8f;
constexpr float kCrossingEm = 0.35f;
constexpr float kValuePadEm = 1.2f;

struct Levels {
  bool low = false;
  bool high = false;
  bool isKnown() const { return low != high; }
  bool isNothing() const { return !low && !high; }
};

Levels levelsBefore(Shape shape) {
  return {(shape & Shape::LowBefore) != Shape::Never, (shape & Shape::HighBefore) != Shape::Never};
}

Levels levelsAfter(Shape shape) {
  return {(shape & Shape::Low) != Shape::Never, (shape & Shape::High) != Shape::Never};
}

bool isLevel(Shape shape) { return shape != Shape::Never && levelsAfter(shape).isKnown(); }

class RowPen {
 public:
  RowPen(const Diagram& diagram, size_t row, const DiagramLayout& layout,
         const std::function<float(std::string_view)>& textWidth, const std::vector<bool>* only)
      : diagram_(diagram), row_(diagram.rows[row]), index_(row), layout_(layout), textWidth_(textWidth), only_(only) {}

  RowInk ink() {
    if (row_.decoder) {
      drawItems();
      joinCovers();
      return std::move(ink_);
    }
    if (!row_.bus.empty()) {
      drawValues();
    } else {
      for (size_t cell = 0; cell < row_.cells.size(); ++cell) {
        if (!isWanted(cell)) continue;
        if (cell % 2 == 0) {
          drawGap(cell / 2);
        } else {
          drawColumn(cell / 2);
        }
      }
    }
    writeTexts();
    joinCovers();
    return std::move(ink_);
  }

 private:
  size_t columns() const { return diagram_.columns.size(); }
  float em(float times) const { return times * layout_.em; }
  bool isWanted(size_t cell) const { return only_ == nullptr || (cell < only_->size() && (*only_)[cell]); }
  const DiagramCell& cellOf(size_t cell) const { return row_.cells[cell]; }
  bool isDemanded(size_t cell) const { return !cellOf(cell).demands.empty(); }

  bool inBlock(size_t cell) const {
    return std::ranges::any_of(diagram_.blocks, [&](const DiagramBlock& block) {
      return block.column == cell / 2 && std::ranges::contains(block.rows, index_);
    });
  }

  void level(float y, float from, float to) {
    if (to <= from) return;
    const auto before = std::ranges::find_if(
        ink_.lines, [&](const InkLine& line) { return line.y1 == y && line.y2 == y && line.x2 == from; });
    if (before != ink_.lines.end()) {
      before->x2 = to;
    } else {
      ink_.lines.push_back({from, y, to, y});
    }
  }

  void levels(const Levels& levels, float from, float to) {
    if (levels.high) level(kHighLine, from, to);
    if (levels.low) level(kLowLine, from, to);
  }

  std::optional<Levels> knownBefore(size_t column) const {
    const Shape shape = cellOf(columnCell(column)).shape;
    if (shape == Shape::Never || inBlock(columnCell(column))) return std::nullopt;
    if (shape == Shape::Either) return Levels{true, true};
    const Levels levels = levelsBefore(shape);
    return levels.isKnown() ? std::optional(levels) : std::nullopt;
  }

  std::optional<Levels> knownAfter(size_t column) const {
    const Shape shape = cellOf(columnCell(column)).shape;
    if (shape == Shape::Never || inBlock(columnCell(column))) return std::nullopt;
    if (shape == Shape::Either) return Levels{true, true};
    const Levels levels = levelsAfter(shape);
    return levels.isKnown() ? std::optional(levels) : std::nullopt;
  }

  bool gapIsFree(size_t gap) const {
    const DiagramCell& cell = cellOf(gapCell(gap));
    if (cell.shape == Shape::Never || inBlock(gapCell(gap)) || isCounted(cell)) return false;
    return !isLevel(cell.shape) && cell.shape != Shape::NoEdge;
  }

  static bool isCounted(const DiagramCell& cell) {
    return std::ranges::any_of(cell.demands, [](const Demand& demand) { return demand.count.has_value(); });
  }

  bool isPiece(size_t column) const {
    const DiagramCell& cell = cellOf(columnCell(column));
    return !cell.demands.empty() && !isEdge(cell.shape) && cell.shape != Shape::Never;
  }

  bool standsAlone(size_t column) const { return isPiece(column) && gapIsFree(column) && gapIsFree(column + 1); }

  float pieceBefore(size_t column) const {
    if (isEdge(cellOf(columnCell(column)).shape)) return layout_.stubBefore(column);
    if (!standsAlone(column)) return 0.0f;
    return knownBefore(column) || isLevel(cellOf(columnCell(column)).shape) ? em(kPieceEm) : 0.0f;
  }

  float pieceAfter(size_t column) const {
    if (isEdge(cellOf(columnCell(column)).shape)) return layout_.stubAfter(column);
    return standsAlone(column) && isLevel(cellOf(columnCell(column)).shape) ? em(kPieceEm) : 0.0f;
  }

  void cover(float left, float right) { ink_.covers.push_back({left, right}); }

  void joinCovers() {
    std::ranges::sort(ink_.covers, {}, &Span::left);
    std::vector<Span> joined;
    for (const Span& cover : ink_.covers) {
      if (!joined.empty() && cover.left <= joined.back().right) {
        joined.back().right = (std::max)(joined.back().right, cover.right);
      } else {
        joined.push_back(cover);
      }
    }
    ink_.covers = std::move(joined);
  }

  void drawItems() {
    for (size_t gap = 0; gap <= columns(); ++gap) {
      if (inBlock(gapCell(gap))) {
        if (isWanted(gapCell(gap))) cover(layout_.gap(gap).left, layout_.gap(gap).right);
        continue;
      }
      const PlacedItems* placed = gap < columns() ? layout_.itemsAt(index_, gap) : nullptr;
      Span beside = layout_.gap(gap);
      if (placed != nullptr) beside.right = placed->left();
      if (isWanted(gapCell(gap)) && beside.width() > 0.0f) {
        const std::string& beginning = cellOf(gapCell(gap)).text;
        if (beginning.empty()) {
          ink_.hatched.push_back(beside);
        } else {
          ink_.texts.push_back({beside, beginning, false, false});
        }
        cover(beside.left, beside.right);
      }
      if (placed == nullptr || !isWanted(columnCell(gap))) continue;
      ink_.items.insert(ink_.items.end(), placed->items.begin(), placed->items.end());
      cover(placed->left(), layout_.column(gap));
    }
  }

  void drawLevel(size_t gap, const Levels& wanted, const Span& across) {
    const std::optional<Levels> before = gap > 0 ? knownAfter(gap - 1) : std::nullopt;
    float left = across.left;
    if (before && before->isKnown() && before->high != wanted.high) {
      left += em(kCrossingEm);
      levels(*before, across.left, left);
      ink_.lines.push_back({left, kHighLine, left, kLowLine});
    }
    levels(wanted, left, across.right);
  }

  void drawGap(size_t gap) {
    const Span across = layout_.gap(gap);
    cover(across.left, across.right);
    const DiagramCell& cell = cellOf(gapCell(gap));
    if (cell.shape == Shape::Never) return;
    if (isLevel(cell.shape)) {
      drawLevel(gap, levelsAfter(cell.shape), across);
      return;
    }
    if (inBlock(gapCell(gap))) return;
    if (cell.shape == Shape::NoEdge) {
      std::optional<Levels> known = gap > 0 ? knownAfter(gap - 1) : std::nullopt;
      if ((!known || !known->isKnown()) && gap < columns()) known = knownBefore(gap);
      levels(known && known->isKnown() ? *known : Levels{true, true}, across.left, across.right);
      return;
    }
    if (isCounted(cell)) {
      ink_.clocks.push_back(across);
      return;
    }
    const float left = across.left + (gap > 0 && !inBlock(columnCell(gap - 1)) ? pieceAfter(gap - 1) : 0.0f);
    const float right = across.right - (gap < columns() && !inBlock(columnCell(gap)) ? pieceBefore(gap) : 0.0f);
    if (right > left) ink_.hatched.push_back({left, right});
  }

  void drawColumn(size_t column) {
    const DiagramCell& cell = cellOf(columnCell(column));
    if (inBlock(columnCell(column))) return;
    const float x = layout_.column(column);
    if (cell.shape == Shape::Never) {
      ink_.never.push_back({x - em(kPieceEm), x + em(kPieceEm)});
      cover(x - em(kPieceEm), x + em(kPieceEm));
      return;
    }
    const float before = gapIsFree(column) ? pieceBefore(column) : 0.0f;
    const float after = gapIsFree(column + 1) ? pieceAfter(column) : 0.0f;
    cover(x - (std::max)(before, em(kCrossingEm)), x + (std::max)(after, em(kCrossingEm)));
    if (cell.shape == Shape::Either) {
      const float half = em(kCrossingEm);
      levels({true, true}, x - before, x - half);
      ink_.lines.push_back({x - half, kHighLine, x + half, kLowLine});
      ink_.lines.push_back({x - half, kLowLine, x + half, kHighLine});
      levels({true, true}, x + half, x + after);
      return;
    }
    if (isEdge(cell.shape)) {
      levels(levelsBefore(cell.shape), x - before, x);
      ink_.lines.push_back({x, kHighLine, x, kLowLine});
      levels(levelsAfter(cell.shape), x, x + after);
      return;
    }
    if (!isPiece(column)) return;
    if (isLevel(cell.shape)) {
      levels(levelsAfter(cell.shape), x - before, x + after);
    } else if (const auto known = knownBefore(column)) {
      levels(*known, x - before, x);
    }
  }

  static bool holds(const DiagramCell& cell) {
    const bool wanted =
        std::ranges::any_of(cell.demands, [](const Demand& demand) { return demand.value.has_value(); });
    return wanted && cell.shape != Shape::Never && levelsAfter(cell.shape).high && !levelsAfter(cell.shape).low;
  }

  bool valueEndsAt(size_t cell) const {
    return cell % 2 != 0 && isDemanded(cell) && cellOf(cell).shape == Shape::Falling;
  }

  void addValue(Span span, size_t cell) {
    ink_.values.push_back({span, cellOf(cell).text, false, false});
    cover(span.left, span.right);
  }

  void drawValues() {
    std::vector<Span> solid;
    size_t cell = 0;
    while (cell < row_.cells.size()) {
      const float half = (textWidth_(cellOf(cell).text) + em(kValuePadEm)) / 2;
      if (valueEndsAt(cell) && (cell == 0 || !holds(cellOf(cell - 1)))) {
        const float x = layout_.column(cell / 2);
        solid.push_back({x - 2 * half, x});
        if (isWanted(cell)) addValue(solid.back(), cell);
        ++cell;
        continue;
      }
      if (!holds(cellOf(cell)) || inBlock(cell)) {
        ++cell;
        continue;
      }
      const size_t first = cell;
      bool wanted = false;
      for (; cell < row_.cells.size() && holds(cellOf(cell)); ++cell) wanted = wanted || isWanted(cell);
      const size_t last = cell - 1;
      Span span{first % 2 == 0 ? layout_.gap(first / 2).left : layout_.column(first / 2),
                last % 2 == 0 ? layout_.gap(last / 2).right : layout_.column(last / 2)};
      if (first == last && first % 2 != 0) {
        const bool begins = cellOf(first).shape == Shape::Rising;
        span = begins ? Span{span.left, span.left + 2 * half} : Span{span.left - half, span.left + half};
      }
      solid.push_back(span);
      if (wanted) addValue(span, first);
    }
    for (size_t gap = 0; gap <= columns(); ++gap) {
      if (!isWanted(gapCell(gap)) || inBlock(gapCell(gap))) continue;
      Span across = layout_.gap(gap);
      cover(across.left, across.right);
      for (const Span& value : solid) {
        const Span open = across;
        if (value.left <= open.left && value.right > open.left) across.left = (std::min)(value.right, open.right);
        if (value.right >= open.right && value.left < open.right) across.right = (std::max)(value.left, open.left);
      }
      if (across.right > across.left) ink_.hatched.push_back(across);
    }
  }

  bool isProblem(size_t cell) const {
    const DiagramCell& there = cellOf(cell);
    if (there.shape != Shape::Never) return false;
    if (cell % 2 != 0) return true;
    const size_t gap = cell / 2;
    if (gap == 0 || gap == columns() || isCounted(there)) return true;
    return !nextToEachOther(cellOf(cell - 1).shape, cellOf(cell + 1).shape);
  }

  void writeTexts() {
    const bool bus = !row_.bus.empty();
    size_t cell = 0;
    while (cell < row_.cells.size()) {
      const std::string& text = cellOf(cell).text;
      if (text.empty() || !isWanted(cell) || (bus && cellOf(cell).shape != Shape::Never)) {
        ++cell;
        continue;
      }
      const size_t first = cell;
      size_t last = cell;
      for (++cell; cell < row_.cells.size() && isWanted(cell); ++cell) {
        if (cellOf(cell).text == text) {
          last = cell;
        } else if (cell % 2 == 0 || !cellOf(cell).text.empty() || cellOf(cell).shape != cellOf(first).shape) {
          break;
        }
      }
      cell = last + 1;
      const float left = first % 2 == 0 ? layout_.gap(first / 2).left : layout_.column(first / 2) - em(kPieceEm);
      const float right = last % 2 == 0 ? layout_.gap(last / 2).right : layout_.column(last / 2) + em(kPieceEm);
      const bool problem = isProblem(first);
      if (problem && first % 2 == 0) ink_.never.push_back({left, right});
      const Shape shape = cellOf(first).shape;
      const bool onPattern = shape != Shape::Never && shape != Shape::NoEdge && !isLevel(shape);
      Span span{left, right};
      for (const Span& hatch : ink_.hatched) {
        if (first == last && hatch.left >= left && hatch.right <= right) span = hatch;
      }
      ink_.texts.push_back({span, text, problem, onPattern});
    }
  }

  const Diagram& diagram_;
  const DiagramRow& row_;
  size_t index_;
  const DiagramLayout& layout_;
  const std::function<float(std::string_view)>& textWidth_;
  const std::vector<bool>* only_;
  RowInk ink_;
};

}

RowInk inkOf(const Diagram& diagram, size_t row, const DiagramLayout& layout,
             const std::function<float(std::string_view)>& textWidth, const std::vector<bool>* only) {
  return RowPen(diagram, row, layout, textWidth, only).ink();
}

}
