/*
 * SPDX-License-Identifier: MIT
 */

#include "diagram_ghost.h"

#include <algorithm>

namespace bitoscope::gui_trigger {

namespace {

class Comparison {
 public:
  Comparison(const DrawnTrigger& before, std::span<const float> edges, const DrawnTrigger& after,
             std::optional<size_t> stepOfPointer, std::span<const float> pointer, float leastGap)
      : before_(before),
        edges_(edges),
        after_(after),
        stepOfPointer_(stepOfPointer),
        pointer_(pointer),
        leastGap_(leastGap) {}

  DiagramGhost ghost() {
    matchColumns();
    placeColumns();
    matchRows();
    for (size_t row = 0; row < after_.diagram.rows.size(); ++row) {
      std::vector<bool>& cells = ghost_.changedCells.emplace_back();
      for (size_t cell = 0; cell < after_.diagram.rows[row].cells.size(); ++cell) cells.push_back(isChanged(row, cell));
    }
    for (const DiagramArrow& arrow : after_.diagram.arrows) ghost_.changedArrows.push_back(isChanged(arrow));
    return std::move(ghost_);
  }

 private:
  const std::vector<DiagramColumn>& oldColumns() const { return before_.diagram.columns; }
  const std::vector<DiagramColumn>& newColumns() const { return after_.diagram.columns; }

  void matchColumns() {
    const auto& oldSteps = before_.row.steps;
    const auto& newSteps = after_.row.steps;
    const size_t shorter = (std::min)(oldSteps.size(), newSteps.size());
    const size_t mostFirst = (std::min)(shorter, stepOfPointer_.value_or(shorter));
    size_t first = 0;
    while (first < mostFirst && oldSteps[first] == newSteps[first]) ++first;
    size_t last = 0;
    while (last < shorter - first && oldSteps[oldSteps.size() - 1 - last] == newSteps[newSteps.size() - 1 - last]) {
      ++last;
    }
    const auto oldOf = [&](size_t step) -> std::optional<size_t> {
      if (step < first) return step;
      if (step + last >= newSteps.size()) return step + oldSteps.size() - newSteps.size();
      return std::nullopt;
    };
    ghost_.columnBefore.resize(newColumns().size());
    std::vector<size_t> oldOpen;
    std::vector<size_t> newOpen;
    std::vector<bool> taken(oldColumns().size(), false);
    for (size_t column = 0; column < newColumns().size(); ++column) {
      const auto step = oldOf(newColumns()[column].step);
      const auto same = std::ranges::find_if(oldColumns(), [&](const DiagramColumn& old) {
        return step == old.step && old.kind == newColumns()[column].kind;
      });
      if (same == oldColumns().end()) {
        newOpen.push_back(column);
        continue;
      }
      ghost_.columnBefore[column] = static_cast<size_t>(same - oldColumns().begin());
      taken[*ghost_.columnBefore[column]] = true;
    }
    for (size_t column = 0; column < taken.size(); ++column) {
      if (!taken[column]) oldOpen.push_back(column);
    }
    if (oldOpen.size() != newOpen.size()) return;
    for (size_t i = 0; i < newOpen.size(); ++i) ghost_.columnBefore[newOpen[i]] = oldOpen[i];
  }

  void placeColumns() {
    ghost_.edges.assign(newColumns().size() + 1, edges_.back());
    size_t column = 0;
    while (column < newColumns().size()) {
      if (const auto& old = ghost_.columnBefore[column]) {
        ghost_.edges[column++] = edges_[*old];
        continue;
      }
      size_t end = column;
      while (end < newColumns().size() && !ghost_.columnBefore[end]) ++end;
      const float left = column == 0 ? 0.0f : ghost_.edges[column - 1];
      const float right = end == newColumns().size() ? edges_.back() : edges_[*ghost_.columnBefore[end]];
      placeBetween(column, end, left, right);
      column = end;
    }
  }

  void placeBetween(size_t first, size_t end, float left, float right) {
    const size_t count = end - first;
    const float share = (right - left) / static_cast<float>(count + 1);
    const float least = (std::min)(leastGap_, share);
    const bool underPointer = count <= pointer_.size();
    for (size_t i = 0; i < count; ++i) {
      const float wanted = underPointer ? pointer_[i] : left + share * static_cast<float>(i + 1);
      const float from = (i == 0 ? left : ghost_.edges[first + i - 1]) + least;
      const float to = right - least * static_cast<float>(count - i);
      ghost_.edges[first + i] = std::clamp(wanted, from, (std::max)(from, to));
    }
  }

  static bool isSameLine(const DiagramRow& one, const DiagramRow& other) {
    if (one.decoder || other.decoder) return one.decoder == other.decoder;
    if (one.channel || other.channel) return one.channel == other.channel;
    if (one.missing || other.missing) return one.missing.has_value() && other.missing.has_value();
    return one.bus == other.bus;
  }

  void matchRows() {
    for (const DiagramRow& row : after_.diagram.rows) {
      const auto same = std::ranges::find_if(before_.diagram.rows,
                                             [&](const DiagramRow& old) { return isSameLine(old, row); });
      ghost_.rowBefore.push_back(same == before_.diagram.rows.end()
                                     ? std::nullopt
                                     : std::optional(static_cast<size_t>(same - before_.diagram.rows.begin())));
    }
  }

  std::optional<size_t> oldColumnAt(float x) const {
    const auto columns = edges_.first(oldColumns().size());
    const auto at = std::ranges::find(columns, x);
    if (at == columns.end()) return std::nullopt;
    return static_cast<size_t>(at - columns.begin());
  }

  size_t oldGapAt(float x) const {
    const auto columns = edges_.first(oldColumns().size());
    return static_cast<size_t>(std::ranges::upper_bound(columns, x) - columns.begin());
  }

  std::optional<size_t> blockIn(const Diagram& diagram, size_t row, size_t cell) const {
    for (size_t i = 0; i < diagram.blocks.size(); ++i) {
      const DiagramBlock& block = diagram.blocks[i];
      if (block.column == cell / 2 && std::ranges::contains(block.rows, row)) return i;
    }
    return std::nullopt;
  }

  bool isDrawnSame(size_t oldRow, size_t oldCell, size_t row, size_t cell) const {
    const DiagramCell& old = before_.diagram.rows[oldRow].cells[oldCell];
    const DiagramCell& now = after_.diagram.rows[row].cells[cell];
    if (old.shape != now.shape || old.text != now.text || old.items != now.items) return false;
    const auto oldBlock = blockIn(before_.diagram, oldRow, oldCell);
    const auto block = blockIn(after_.diagram, row, cell);
    if (oldBlock.has_value() != block.has_value()) return false;
    return !block || before_.diagram.blocks[*oldBlock].text == after_.diagram.blocks[*block].text;
  }

  bool isChanged(size_t row, size_t cell) const {
    if (!ghost_.rowBefore[row]) return true;
    const size_t oldRow = *ghost_.rowBefore[row];
    const size_t column = cell / 2;
    if (cell % 2 != 0) {
      const float x = ghost_.edges[column];
      const auto old = oldColumnAt(x);
      return !isDrawnSame(oldRow, old ? columnCell(*old) : gapCell(oldGapAt(x)), row, cell);
    }
    const float left = column == 0 ? 0.0f : ghost_.edges[column - 1];
    const float right = ghost_.edges[column];
    const size_t firstGap = oldGapAt(left);
    for (size_t gap = firstGap; gap <= oldColumns().size(); ++gap) {
      if (!isDrawnSame(oldRow, gapCell(gap), row, cell)) return true;
      if (gap == oldColumns().size() || edges_[gap] >= right) return false;
      if (!isDrawnSame(oldRow, columnCell(gap), row, cell)) return true;
    }
    return false;
  }

  bool isChanged(const DiagramArrow& arrow) const {
    return std::ranges::none_of(before_.diagram.arrows, [&](const DiagramArrow& old) {
      return old.text == arrow.text && old.role == arrow.role && edges_[old.from] == ghost_.edges[arrow.from] &&
             edges_[old.to] == ghost_.edges[arrow.to];
    });
  }

  const DrawnTrigger& before_;
  std::span<const float> edges_;
  const DrawnTrigger& after_;
  std::optional<size_t> stepOfPointer_;
  std::span<const float> pointer_;
  float leastGap_;
  DiagramGhost ghost_;
};

}

DiagramGhost ghostOf(const DrawnTrigger& before, std::span<const float> edges, const DrawnTrigger& after,
                     std::optional<size_t> stepOfPointer, std::span<const float> pointer, float leastGap) {
  return Comparison(before, edges, after, stepOfPointer, pointer, leastGap).ghost();
}

}
