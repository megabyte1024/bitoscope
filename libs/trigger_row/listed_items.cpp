/*
 * SPDX-License-Identifier: MIT
 */

#include "listed_items.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "item_order.h"
#include "large_memory.h"
#include "wait_guard.h"

namespace bitoscope::trigger_row {

using trigger_items::DecodedItem;

namespace {

constexpr uint64_t kNone = std::numeric_limits<uint64_t>::max();

}

ListedItems::ListedItems(std::vector<DecodedItem> items) : items_(std::move(items)) {
  if (memoryBytes() >= free_worker::kLargeFreeBytes) wait_guard::mayWait("ListedItems::ListedItems");
  std::ranges::sort(items_, trigger_items::comesBefore);
  leastBeginFrom_.resize(items_.size() / kBlock + 1, kNone);
  uint64_t least = kNone;
  for (size_t i = items_.size(); i-- > 0;) {
    least = (std::min)(least, items_[i].begin);
    if (i % kBlock == 0) leastBeginFrom_[i / kBlock] = least;
  }
}

ListedItems::~ListedItems() {
  free_worker::mayFree(memoryBytes(), "ListedItems::~ListedItems");
  free_worker::givePagesBack(items_.data(), items_.capacity() * sizeof(DecodedItem));
}

std::expected<trigger_items::SourceNews, std::string> ListedItems::itemsEndingIn(uint64_t firstSample,
                                                                                 uint64_t samples) const {
  const auto from = std::ranges::lower_bound(items_, firstSample, {}, &DecodedItem::end);
  const auto to = std::ranges::lower_bound(from, items_.end(), firstSample + samples, {}, &DecodedItem::end);
  trigger_items::SourceNews news;
  news.items.assign(from, to);
  uint64_t least = kNone;
  size_t later = static_cast<size_t>(to - items_.begin());
  for (; later < items_.size() && later % kBlock != 0; ++later) least = (std::min)(least, items_[later].begin);
  if (later < items_.size()) least = (std::min)(least, leastBeginFrom_[later / kBlock]);
  news.laterItemsBeginAt = least;
  return news;
}

size_t ListedItems::memoryBytes() const {
  return items_.capacity() * sizeof(DecodedItem) + leastBeginFrom_.capacity() * sizeof(uint64_t);
}

}
