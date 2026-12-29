/*
 * SPDX-License-Identifier: MIT
 */

#include "result_budget.h"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace bitoscope::annotation_groups {

std::optional<std::uint64_t> parseBudgetMib(std::string_view text) {
  if (text.empty()) return std::nullopt;
  std::uint64_t mib = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    mib = mib * 10 + static_cast<std::uint64_t>(c - '0');
    if (mib > kMaximumBudgetMib) return std::nullopt;
  }
  if (mib == 0) return std::nullopt;
  return mib;
}

std::optional<std::uint64_t> budgetMibFromEnvironment() {
#ifdef _MSC_VER
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, kBudgetEnvironmentVariable) != 0 || value == nullptr) return std::nullopt;
  const std::string text(value);
  std::free(value);
  return parseBudgetMib(text);
#else
  const char* value = std::getenv(kBudgetEnvironmentVariable);
  if (value == nullptr) return std::nullopt;
  return parseBudgetMib(value);
#endif
}

std::uint64_t halfInWholeMib(std::uint64_t bytes) { return bytes / 2 / kMiB * kMiB; }

std::optional<std::uint64_t> namedBudgetBytes(std::optional<std::uint64_t> environmentMib,
                                              std::uint64_t preferenceMib) {
  if (environmentMib) return *environmentMib * kMiB;
  if (preferenceMib != 0 && preferenceMib <= kMaximumBudgetMib) return preferenceMib * kMiB;
  return std::nullopt;
}

std::uint64_t decoderBudgetBytes(std::optional<std::uint64_t> environmentMib, std::uint64_t preferenceMib,
                                 std::optional<std::uint64_t> freeBytes) {
  if (const auto named = namedBudgetBytes(environmentMib, preferenceMib)) return *named;
  if (!freeBytes) return kMinimumAutomaticBudgetBytes;
  return (std::max)(halfInWholeMib(*freeBytes), kMinimumAutomaticBudgetBytes);
}

}
