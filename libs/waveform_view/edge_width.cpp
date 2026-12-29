/*
 * SPDX-License-Identifier: MIT
 */

#include "edge_width.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "waveform_pixel.h"

namespace bitoscope::waveform_view {

namespace {

struct ColumnRange {
  uint32_t first = 0;
  uint32_t last = 0;
};

struct Growth {
  uint32_t before = 0;
  uint32_t after = 0;
};

Growth growthBy(uint32_t columns) { return Growth{columns - columns / 2, columns / 2}; }

std::optional<ColumnRange> paintedColumns(const DenseSpan& span, uint32_t width) {
  const DenseSpanPaint paint = denseSpanPaint(span, width);
  if (paint.count == 0) return std::nullopt;
  return ColumnRange{paint.parts[0].firstColumn, paint.parts[paint.count - 1].lastColumn};
}

class FullHeightRuns {
 public:
  FullHeightRuns(std::span<const uint8_t> columns, std::span<const DenseSpan> spans)
      : columns_(columns), spans_(spans), width_(static_cast<uint32_t>(columns.size())) {
    takeNextBlock();
  }

  struct Run {
    ColumnRange columns;
    bool holdsBlock = false;
  };

  std::optional<Run> next() {
    while (at_ < width_ && !fullHeightAt(at_)) ++at_;
    if (at_ >= width_) return std::nullopt;
    Run run{ColumnRange{at_, at_}, false};
    for (; at_ < width_ && fullHeightAt(at_); ++at_) {
      run.columns.last = at_;
      run.holdsBlock = run.holdsBlock || inBlock(at_);
    }
    return run;
  }

 private:
  void takeNextBlock() {
    block_.reset();
    while (nextSpan_ < spans_.size() && !block_.has_value()) block_ = paintedColumns(spans_[nextSpan_++], width_);
  }

  bool inBlock(uint32_t column) {
    while (block_.has_value() && block_->last < column) takeNextBlock();
    return block_.has_value() && block_->first <= column;
  }

  bool fullHeightAt(uint32_t column) {
    const bool hasBefore = column > 0;
    const auto before = hasBefore ? static_cast<PixelLevel>(columns_[column - 1]) : PixelLevel::NoData;
    return inBlock(column) || isFullHeight(static_cast<PixelLevel>(columns_[column]), hasBefore, before);
  }

  std::span<const uint8_t> columns_;
  std::span<const DenseSpan> spans_;
  uint32_t width_ = 0;
  size_t nextSpan_ = 0;
  std::optional<ColumnRange> block_;
  uint32_t at_ = 0;
};

Growth wantedGrowth(const FullHeightRuns::Run& run, uint32_t edgeColumns) {
  const uint32_t drawn = run.columns.last - run.columns.first + 1;
  if (!run.holdsBlock) return growthBy(edgeColumns - 1);
  return growthBy(edgeColumns > drawn ? edgeColumns - drawn : 0);
}

}

void widenEdges(std::span<uint8_t> columns, std::span<const DenseSpan> spans, uint32_t edgeColumns) {
  if (edgeColumns <= 1 || columns.empty()) return;
  const auto width = static_cast<uint32_t>(columns.size());
  constexpr auto kFullHeight = static_cast<uint8_t>(PixelLevel::Transition);
  constexpr auto kNoData = static_cast<uint8_t>(PixelLevel::NoData);

  std::vector<ColumnRange> grown;
  uint32_t firstFree = 0;
  FullHeightRuns runs(columns, spans);
  std::optional<FullHeightRuns::Run> run = runs.next();
  while (run.has_value()) {
    const std::optional<FullHeightRuns::Run> following = runs.next();
    const Growth wanted = wantedGrowth(*run, edgeColumns);
    uint32_t lastFree = width - 1;
    if (following.has_value()) {
      const uint32_t gap = following->columns.first - run->columns.last - 1;
      const uint32_t left = (std::min)(wantedGrowth(*following, edgeColumns).before, gap - 1);
      lastFree = following->columns.first - left - 2;
    }
    ColumnRange wide = run->columns;
    for (uint32_t i = 0; i < wanted.before && wide.first > firstFree && columns[wide.first - 1] != kNoData; ++i) {
      --wide.first;
    }
    for (uint32_t i = 0; i < wanted.after && wide.last < lastFree && columns[wide.last + 1] != kNoData; ++i) {
      ++wide.last;
    }
    const bool changed = wide.first != run->columns.first || wide.last != run->columns.last;
    if (changed) grown.push_back(wide);
    firstFree = wide.last + 2;
    run = following;
  }
  for (const ColumnRange& range : grown) {
    std::fill(columns.begin() + range.first, columns.begin() + range.last + 1, kFullHeight);
  }
}

}
