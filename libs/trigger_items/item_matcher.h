/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "item_rule.h"
#include "vocabulary.h"

namespace bitoscope::trigger_items {

struct Completion {
  uint64_t end = 0;
  uint64_t firstItem = 0;
  bool operator==(const Completion&) const = default;
};

struct Taken {
  uint64_t begin = 0;
  std::optional<Completion> completion;
  bool operator==(const Taken&) const = default;
};

std::optional<std::string> startProblem(uint64_t number, uint64_t every);

std::optional<std::string> numberProblem(const NumberEntry& number);

class ItemMatcher {
 public:
  static std::expected<void, std::string> check(const ItemStepRule& rule, const Vocabulary& vocabulary);
  static std::expected<ItemMatcher, std::string> create(ItemStepRule rule, const Vocabulary& vocabulary);

  void add(std::span<const DecodedItem> items, std::vector<Taken>& out);
  uint64_t itemsFromStart() const { return itemsBeforePattern() + length_; }

 private:
  struct Seen {
    uint32_t kind = 0;
    uint64_t value = 0;
  };

  ItemMatcher(ItemStepRule rule, const Vocabulary& vocabulary);

  bool counts(const DecodedItem& item) const;
  uint64_t itemsBeforePattern() const { return rule_.number == 0 ? 0 : rule_.number - 1; }
  const Seen& back(size_t age) const { return seen_[(next_ + seen_.size() - 1 - age) % seen_.size()]; }
  bool matchesEnding() const;
  bool fits(const ItemEntry& entry, const Seen& item) const;
  bool numberFits(const NumberEntry& number) const;
  std::optional<Completion> completionAt(uint64_t end) const;

  ItemStepRule rule_;
  Vocabulary vocabulary_;
  std::vector<uint32_t> named_;
  std::vector<size_t> entryAt_;
  size_t length_ = 0;
  std::vector<Seen> seen_;
  size_t next_ = 0;
  uint64_t counted_ = 0;
};

}
