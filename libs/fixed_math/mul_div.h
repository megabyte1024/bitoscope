/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

namespace bitoscope::fixed_math {

uint64_t mulDivFloor(uint64_t a, uint64_t b, uint64_t c);

uint64_t mulDivRound(uint64_t a, uint64_t b, uint64_t c);

std::optional<uint64_t> mulDivCeil(uint64_t a, uint64_t b, uint64_t c);

}
