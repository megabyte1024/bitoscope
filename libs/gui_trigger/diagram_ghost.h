/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "diagram.h"
#include "row_spec.h"

namespace bitoscope::gui_trigger {

struct DrawnTrigger {
  const trigger_row::RowSpec& row;
  const Diagram& diagram;
};

struct DiagramGhost {
  std::vector<float> edges;
  std::vector<std::optional<size_t>> columnBefore;
  std::vector<std::optional<size_t>> rowBefore;
  std::vector<std::vector<bool>> changedCells;
  std::vector<bool> changedArrows;
};

DiagramGhost ghostOf(const DrawnTrigger& before, std::span<const float> edges, const DrawnTrigger& after,
                     std::optional<size_t> stepOfPointer, std::span<const float> pointer, float leastGap);

}
