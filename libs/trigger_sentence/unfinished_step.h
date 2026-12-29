/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "row_spec.h"

namespace bitoscope::trigger_sentence {

trigger_row::RowSpec onlyStep(const trigger_row::RowSpec& row, size_t step);

std::optional<std::string> unfinishedText(const trigger_row::RowSpec& row, size_t step);

}
