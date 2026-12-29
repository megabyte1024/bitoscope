/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include "item_rule.h"
#include "row_search.h"
#include "source_news.h"

namespace bitoscope::trigger_row {

class ListedItems final : public StoredItems {
 public:
  explicit ListedItems(std::vector<trigger_items::DecodedItem> items);
  ~ListedItems() override;
  ListedItems(ListedItems&&) noexcept = default;
  ListedItems& operator=(ListedItems&&) noexcept = default;

  std::expected<trigger_items::SourceNews, std::string> itemsEndingIn(uint64_t firstSample,
                                                                      uint64_t samples) const override;
  size_t memoryBytes() const;

 private:
  static constexpr size_t kBlock = 1024;

  std::vector<trigger_items::DecodedItem> items_;
  std::vector<uint64_t> leastBeginFrom_;
};

}
