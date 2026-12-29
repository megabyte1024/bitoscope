/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace bitoscope::free_worker {

inline constexpr std::uint64_t kLargeFreeBytes = std::uint64_t{16} << 20;

void mayFree(std::uint64_t bytes, std::string_view what);

void givePagesBack(const void* memory, std::size_t bytes);

std::size_t giveWholePagesBack(const void* memory, std::size_t bytes);

}
