/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "annotation_groups.h"
#include "annotation_reader.h"
#include "annotation_row_summary.h"
#include "decoder.h"
#include "decoder_visibility.h"
#include "viewport.h"

namespace bitoscope::waveform_view {

struct ErrorLines {
  std::vector<std::uint32_t> classes;
  std::uint32_t lineColumns = 1;
  std::optional<double> hexagonAboveColumns = std::nullopt;
  bool operator==(const ErrorLines&) const = default;
};

std::vector<std::uint32_t> errorClassesOf(std::span<const decode::AnnotationClass> classes);

std::vector<ColumnRun> errorLineRuns(annotation_groups::AnnotationReader& reader, std::uint32_t row,
                                     const DecoderVisibility& visibility, const ErrorLines& lines,
                                     const Viewport& columns, std::uint32_t columnCount);

std::optional<annotation_groups::AnnotationRef> errorLineAt(annotation_groups::AnnotationReader& reader,
                                                            std::uint32_t row, const DecoderVisibility& visibility,
                                                            const ErrorLines& lines, const Viewport& columns,
                                                            std::uint32_t columnCount, std::uint32_t column);

}
