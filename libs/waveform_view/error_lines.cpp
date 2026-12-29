/*
 * SPDX-License-Identifier: MIT
 */

#include "error_lines.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "annotation_shape.h"
#include "column_of_sample.h"

namespace bitoscope::waveform_view {

using annotation_groups::AnnotationGroups;
using annotation_groups::AnnotationReader;
using annotation_groups::AnnotationRef;

namespace {

class ErrorsInView {
 public:
  ErrorsInView(AnnotationReader& reader, const ErrorLines& lines, const Viewport& columns, std::uint32_t columnCount)
      : reader_(reader), lines_(lines), columns_(columns), first_(columns.firstVisibleSample()),
        spp_(columns.samplesPerPixel()), columnCount_(columnCount) {}

  double columnOf(std::uint64_t sample) const { return columnOfSample(sample, first_, spp_); }

  std::size_t firstEndingPast(std::size_t g, double column) const {
    const AnnotationGroups& groups = reader_.groups();
    std::size_t lo = 0;
    std::size_t hi = groups.groupSize(g);
    while (lo < hi) {
      const std::size_t mid = lo + (hi - lo) / 2;
      if (columnOf(groups.maxEndThrough(g, mid)) > column) {
        hi = mid;
      } else {
        lo = mid + 1;
      }
    }
    return lo;
  }

  std::size_t nextToLight(std::size_t g, std::size_t i, double litTo) {
    if (!reader_.groups().groupRegular(g)) return i + 1;
    const std::size_t past = reader_.firstBeginNotBefore(
      g, i + 1, [&](std::uint64_t begin) { return columnOf(begin) <= litTo; }, probes_);
    return past > i + 1 && columnOf(reader_.end(g, past - 1)) > litTo ? past - 1 : past;
  }

  bool drawnAsLine(std::uint64_t begin, std::uint64_t end) const {
    if (end <= begin) return false;
    if (!lines_.hexagonAboveColumns) return true;
    const AnnotationSpan span = annotationSpanColumns(columns_, begin, end, static_cast<double>(columnCount_));
    return span.x1 - span.x0 <= *lines_.hexagonAboveColumns;
  }

  void light(std::size_t g, std::vector<char>& lit) {
    const double width = static_cast<double>(columnCount_);
    const std::size_t n = reader_.groups().groupSize(g);
    for (std::size_t i = firstEndingPast(g, 0.0); i < n;) {
      const auto [begin, length] = reader_.span(g, i);
      const double from = std::floor(columnOf(begin));
      if (from >= width) return;
      const double past = std::ceil(columnOf(begin + length));
      if (past <= 0.0 || !drawnAsLine(begin, begin + length)) {
        ++i;
        continue;
      }
      const auto a = static_cast<std::size_t>((std::max)(0.0, from));
      const auto z = static_cast<std::size_t>((std::min)(width, (std::max)(past, from + lines_.lineColumns)));
      std::fill(lit.begin() + static_cast<std::ptrdiff_t>(a), lit.begin() + static_cast<std::ptrdiff_t>(z), char{1});
      const bool sameColumnLightsNoMore = from + 1.0 == past;
      i = sameColumnLightsNoMore ? nextToLight(g, i, past) : i + 1;
    }
  }

  std::optional<std::size_t> lighting(std::size_t g, std::uint32_t column, std::uint32_t touchedColumn) {
    const double left = static_cast<double>(touchedColumn);
    const std::size_t n = reader_.groups().groupSize(g);
    for (std::size_t i = firstEndingPast(g, left); i < n; ++i) {
      const auto [begin, length] = reader_.span(g, i);
      if (columnOf(begin) >= left + 1.0) return std::nullopt;
      const double end = columnOf(begin + length);
      const bool reaches =
        end > static_cast<double>(column) || std::floor(columnOf(begin)) + lines_.lineColumns > static_cast<double>(column);
      if (end > left && reaches && drawnAsLine(begin, begin + length)) return i;
    }
    return std::nullopt;
  }

 private:
  AnnotationReader& reader_;
  const ErrorLines& lines_;
  const Viewport& columns_;
  const double first_;
  const double spp_;
  const std::uint32_t columnCount_;
  std::size_t probes_ = 0;
};

std::vector<std::size_t> errorGroups(const AnnotationGroups& groups, std::uint32_t row,
                                     const DecoderVisibility& visibility, const ErrorLines& lines) {
  std::vector<std::size_t> out;
  const auto [first, last] = groups.rowGroups(row);
  for (std::size_t g = first; g < last; ++g) {
    const std::uint32_t cls = groups.groupClass(g);
    if (std::ranges::contains(lines.classes, cls) && !classHidden(visibility, row, cls)) out.push_back(g);
  }
  return out;
}

}

std::vector<std::uint32_t> errorClassesOf(std::span<const decode::AnnotationClass> classes) {
  std::vector<std::uint32_t> out;
  for (const decode::AnnotationClass& cls : classes) {
    if (cls.role == decode::AnnotationRole::Error) out.push_back(cls.id);
  }
  return out;
}

std::vector<ColumnRun> errorLineRuns(AnnotationReader& reader, std::uint32_t row, const DecoderVisibility& visibility,
                                     const ErrorLines& lines, const Viewport& columns, std::uint32_t columnCount) {
  const std::vector<std::size_t> errors = errorGroups(reader.groups(), row, visibility, lines);
  if (errors.empty() || !(columns.samplesPerPixel() > 0.0)) return {};
  std::vector<char> lit(columnCount, 0);
  ErrorsInView view(reader, lines, columns, columnCount);
  for (const std::size_t g : errors) view.light(g, lit);
  const std::uint32_t cls = reader.groups().groupClass(errors.front());
  std::vector<ColumnRun> out;
  for (std::uint32_t c = 0; c < columnCount; ++c) {
    if (lit[c] == 0) continue;
    if (!out.empty() && out.back().lastColumn + 1 == c) {
      out.back().lastColumn = c;
    } else {
      out.push_back({c, c, cls});
    }
  }
  return out;
}

std::optional<AnnotationRef> errorLineAt(AnnotationReader& reader, std::uint32_t row,
                                         const DecoderVisibility& visibility, const ErrorLines& lines,
                                         const Viewport& columns, std::uint32_t columnCount, std::uint32_t column) {
  if (column >= columnCount || !(columns.samplesPerPixel() > 0.0)) return std::nullopt;
  const std::vector<std::size_t> errors = errorGroups(reader.groups(), row, visibility, lines);
  ErrorsInView view(reader, lines, columns, columnCount);
  for (std::uint32_t back = 0; back < lines.lineColumns && back <= column; ++back) {
    for (const std::size_t g : errors) {
      if (const auto i = view.lighting(g, column, column - back)) return AnnotationRef{static_cast<std::uint32_t>(g), *i};
    }
  }
  return std::nullopt;
}

}
