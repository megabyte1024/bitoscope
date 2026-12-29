/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <variant>
#include <vector>

#include "item_rule.h"
#include "vocabulary.h"

namespace bitoscope::trigger_items {

struct AskedNumber {
  NumberEntry limits{};
  std::string kind{};
  bool operator==(const AskedNumber& other) const;
};

struct AskedItems {
  std::string row{};
  std::variant<std::vector<std::string>, AskedNumber> wanted{};
  uint64_t number = 0;
  uint64_t every = 0;
  bool operator==(const AskedItems&) const = default;
};

inline constexpr size_t kMostAskedCharacters = 1'000;

std::expected<void, std::string> checkAsked(const AskedItems& asked);

std::expected<ItemStepRule, std::string> ruleOf(const AskedItems& asked, const Vocabulary& vocabulary);

}
