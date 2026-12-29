/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "annotation_groups.h"
#include "annotation_lane_layout.h"
#include "annotation_reader.h"
#include "lane_coverage.h"

namespace bitoscope::waveform_view {

inline constexpr std::size_t kLaneSummaryAnnotationsPerColumn = 4;

bool laneNeedsSummary(std::size_t annotationsInView, std::uint32_t widthPixels);

struct LaneTextMark {
  annotation_groups::AnnotationRef annotation;
  std::uint32_t firstColumn = 0;
  std::uint32_t lastColumn = 0;
  bool operator==(const LaneTextMark&) const = default;
};

struct AnnotationLaneSummary {
  std::vector<LaneTextMark> textMarks;
  std::vector<std::uint32_t> tickColumns;
  std::size_t decided = 0;
};

AnnotationLaneSummary summarizeLane(const annotation_groups::AnnotationGroups& groups, double firstVisibleSample,
                                    double samplesPerPixel, std::uint32_t widthPixels,
                                    std::uint32_t minTextColumns = 8);
AnnotationLaneSummary summarizeLane(annotation_groups::AnnotationReader& reader, double firstVisibleSample,
                                    double samplesPerPixel, std::uint32_t widthPixels,
                                    std::uint32_t minTextColumns = 8);
AnnotationLaneSummary summarizeLane(annotation_groups::AnnotationReader& reader, const LaneCoverage& coverage,
                                    double firstVisibleSample, double samplesPerPixel, std::uint32_t widthPixels,
                                    std::uint32_t minTextColumns = 8);

}
