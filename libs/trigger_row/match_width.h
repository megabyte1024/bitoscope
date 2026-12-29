/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

#include "bound_row.h"
#include "row_search.h"

namespace bitoscope::trigger_row {

std::expected<std::optional<uint64_t>, std::string> matchWidth(const BoundRow& row, const LineSource& source,
                                                               uint64_t sample);

}
