/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "annotation_groups.h"
#include "annotation_lane_index.h"
#include "annotation_reader.h"
#include "decoder_visibility.h"
#include "lane_coverage.h"

namespace bitoscope::waveform_view {

struct ColumnRun {
  std::uint32_t firstColumn = 0;
  std::uint32_t lastColumn = 0;
  std::uint32_t cls = 0;
  bool operator==(const ColumnRun&) const = default;
};

struct RowSummary {
  std::vector<ColumnRun> runs;
  std::size_t probes = 0;
  std::size_t decided = 0;
};

RowSummary summarizeRow(const annotation_groups::AnnotationGroups& groups, std::uint32_t row,
                        const DecoderVisibility& visibility, double firstVisibleSample, double samplesPerPixel,
                        std::uint32_t widthPixels);
RowSummary summarizeRow(annotation_groups::AnnotationReader& reader, std::uint32_t row,
                        const DecoderVisibility& visibility, double firstVisibleSample, double samplesPerPixel,
                        std::uint32_t widthPixels);

std::optional<annotation_groups::AnnotationRef> rowAnnotationAt(const annotation_groups::AnnotationGroups& groups,
                                                                std::uint32_t row, const DecoderVisibility& visibility,
                                                                double firstVisibleSample, double samplesPerPixel,
                                                                std::uint32_t widthPixels, std::uint32_t column);
std::optional<annotation_groups::AnnotationRef> rowAnnotationAt(annotation_groups::AnnotationReader& reader,
                                                                std::uint32_t row, const DecoderVisibility& visibility,
                                                                double firstVisibleSample, double samplesPerPixel,
                                                                std::uint32_t widthPixels, std::uint32_t column);

RowSummary summarizeGroupsAs(const annotation_groups::AnnotationGroups& groups,
                             std::span<const std::size_t> groupNumbers, std::uint32_t cls, double firstVisibleSample,
                             double samplesPerPixel, std::uint32_t widthPixels);
RowSummary summarizeGroupsAs(annotation_groups::AnnotationReader& reader, std::span<const std::size_t> groupNumbers,
                             std::uint32_t cls, double firstVisibleSample, double samplesPerPixel,
                             std::uint32_t widthPixels);
RowSummary summarizeRow(annotation_groups::AnnotationReader& reader, const LaneCoverage& coverage, std::uint32_t row,
                        const DecoderVisibility& visibility, double firstVisibleSample, double samplesPerPixel,
                        std::uint32_t widthPixels);
RowSummary summarizeGroupsAs(annotation_groups::AnnotationReader& reader, const LaneCoverage& coverage,
                             std::span<const std::size_t> groupNumbers, std::uint32_t cls, double firstVisibleSample,
                             double samplesPerPixel, std::uint32_t widthPixels);

std::size_t firstSpanPast(const annotation_groups::AnnotationGroups& groups, std::size_t g, double x,
                          double firstVisibleSample, double samplesPerPixel, std::size_t& probes);
std::size_t firstSpanPast(annotation_groups::AnnotationReader& reader, std::size_t g, double x,
                          double firstVisibleSample, double samplesPerPixel, std::size_t& probes);

std::vector<ColumnRun> withoutColumns(std::span<const ColumnRun> runs, std::span<const LaneTextMark> marks);

std::vector<ColumnRun> solidRuns(std::span<const ColumnRun> runs, std::span<const std::uint32_t> errorClasses = {});

struct CondensedMark {
  std::uint32_t firstColumn = 0;
  std::uint32_t lastColumn = 0;
  std::uint32_t cls = 0;
  std::uint64_t samples = 0;
};

std::vector<ColumnRun> solidBlocks(std::span<const CondensedMark> marks,
                                   std::span<const std::uint32_t> errorClasses = {});

}
