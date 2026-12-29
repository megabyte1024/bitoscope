/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "annotation_reader.h"
#include "annotation_shape.h"
#include "decoder.h"
#include "decoder_visibility.h"

namespace bitoscope::waveform_view {

struct RowLayout {
  std::vector<decode::Annotation> annotations;
  std::vector<RowMark> marks;
  std::string failure;
  bool operator==(const RowLayout&) const = default;
};

std::vector<RowLayout> layoutAnnotationRows(const annotation_groups::AnnotationGroups& groups,
                                            const annotation_groups::AnnotationRange& range,
                                            std::span<const decode::AnnotationRow> rows,
                                            const DecoderVisibility& visibility, double firstVisibleSample,
                                            double samplesPerPixel, std::uint32_t widthPixels);
std::vector<RowLayout> layoutAnnotationRows(annotation_groups::AnnotationReader& reader,
                                            const annotation_groups::AnnotationRange& range,
                                            std::span<const decode::AnnotationRow> rows,
                                            const DecoderVisibility& visibility, double firstVisibleSample,
                                            double samplesPerPixel, std::uint32_t widthPixels);

}
