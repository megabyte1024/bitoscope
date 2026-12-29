/*
 * SPDX-License-Identifier: MIT
 */

#include "held_items.h"

#include <algorithm>
#include <utility>

namespace bitoscope::decode {

namespace {

constexpr std::size_t kFirstBlockItems = 64;
constexpr std::size_t kMostBlockItems = 2048;

}

bool HeldItems::add(std::span<const StreamItem> batch, AnnotationMemory& memory) {
  while (!batch.empty()) {
    if (blocks_.empty() || blocks_.back().size() == blocks_.back().capacity()) {
      const std::size_t items = std::clamp(size_, kFirstBlockItems, kMostBlockItems);
      if (!memory.acquire(items * sizeof(StreamItem))) return false;
      charged_ += items * sizeof(StreamItem);
      blocks_.emplace_back().reserve(items);
    }
    std::vector<StreamItem>& last = blocks_.back();
    const auto now = batch.first((std::min)(batch.size(), last.capacity() - last.size()));
    last.insert(last.end(), now.begin(), now.end());
    size_ += now.size();
    batch = batch.subspan(now.size());
  }
  return true;
}

void HeldItems::freeInto(AnnotationMemory& memory) {
  std::vector<std::vector<StreamItem>>().swap(blocks_);
  size_ = 0;
  if (const std::size_t charged = std::exchange(charged_, 0); charged != 0) memory.release(charged);
}

std::optional<StreamItem> HeldItemsInput::next() {
  while (block_ < items_.blocks_.size() && at_ == items_.blocks_[block_].size()) {
    ++block_;
    at_ = 0;
  }
  if (block_ == items_.blocks_.size()) return std::nullopt;
  return items_.blocks_[block_][at_++];
}

}
