/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace bitoscope::capture {

std::shared_ptr<uint8_t[]> makeArenaBlock(size_t bytes);

size_t givePagesOfBlockBack(const std::shared_ptr<uint8_t[]>& block, size_t from, size_t end);

}
