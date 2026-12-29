/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace bitoscope::annotation_groups {

inline constexpr std::uint64_t kMiB = std::uint64_t{1} << 20;
inline constexpr std::uint64_t kMinimumAutomaticBudgetBytes = 256 * kMiB;
inline constexpr std::uint64_t kMaximumBudgetMib = std::uint64_t{1} << 24;
inline constexpr const char* kBudgetEnvironmentVariable = "BITOSCOPE_DECODER_BUDGET_MIB";

std::optional<std::uint64_t> parseBudgetMib(std::string_view text);
std::optional<std::uint64_t> budgetMibFromEnvironment();

std::uint64_t halfInWholeMib(std::uint64_t bytes);
std::optional<std::uint64_t> namedBudgetBytes(std::optional<std::uint64_t> environmentMib, std::uint64_t preferenceMib);

std::uint64_t decoderBudgetBytes(std::optional<std::uint64_t> environmentMib, std::uint64_t preferenceMib,
                                 std::optional<std::uint64_t> freeBytes);

}
