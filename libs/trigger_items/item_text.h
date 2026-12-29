/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "item_rule.h"
#include "vocabulary.h"

namespace bitoscope::trigger_items {

struct Mistake {
  size_t at = 0;
  size_t length = 0;
  std::string message;
};

std::expected<std::vector<ItemEntry>, Mistake> parseItems(std::string_view text, const Vocabulary& vocabulary,
                                                          std::optional<uint32_t> row = std::nullopt);

std::string writeItems(const std::vector<ItemEntry>& entries, const Vocabulary& vocabulary);

std::vector<uint32_t> kindsNamed(std::string_view name, const Vocabulary& vocabulary);

std::expected<std::vector<uint32_t>, std::string> kindsInRow(const std::vector<uint32_t>& kinds,
                                                             const Vocabulary& vocabulary, uint32_t row);

std::expected<void, std::string> valuesInRow(const Vocabulary& vocabulary, uint32_t row);

std::string noKindNamed(std::string_view name, const Vocabulary& vocabulary);

std::string numberText(int64_t number);

std::string valueText(uint64_t value, uint64_t unknown, uint32_t digits);

}
