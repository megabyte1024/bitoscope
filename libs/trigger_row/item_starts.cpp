/*
 * SPDX-License-Identifier: MIT
 */

#include "item_starts.h"

#include <algorithm>
#include <bit>

namespace bitoscope::trigger_row {

using words::Word;

namespace {

uint64_t oldestIn(Word starts, uint64_t base) { return base + static_cast<unsigned>(std::countr_zero(starts)); }
uint64_t newestIn(Word starts, uint64_t base) { return base + 63 - static_cast<unsigned>(std::countl_zero(starts)); }

}

ItemStarts::ItemStarts(uint64_t every, size_t mostOpenWords)
    : every_(every), mostOpenWords_(mostOpenWords), newest_(static_cast<size_t>((std::max)(every, uint64_t{1}))) {}

void ItemStarts::add(Word starts, uint64_t base) {
  if (starts == 0) return;
  open_.push_back({base, starts});
  if (open_.size() > mostOpenWords_) thinOldest();
}

void ItemStarts::thinOldest() {
  const Open& oldest = open_.front();
  if (!thinned_) {
    const uint64_t first = oldestIn(oldest.starts, oldest.base);
    thinned_ = {.oldestPossible = first, .oldest = first};
  }
  thinned_->newest = newestIn(oldest.starts, oldest.base);
  open_.pop_front();
}

bool ItemStarts::countsFor(uint64_t firstItem, uint64_t item) const {
  return firstItem == item || (every_ != 0 && firstItem < item && (item - firstItem) % every_ == 0);
}

ItemStarts::Answer ItemStarts::hasStart(uint64_t from, uint64_t to, uint64_t item) {
  if (from > to) return Answer::No;
  const uint64_t noItemToldLaterBeginsBefore = newestBegin_;
  assignItems((std::min)(to, noItemToldLaterBeginsBefore));
  takeUpTo(item);
  const std::optional<Start>& newest = newest_[static_cast<size_t>(item % newest_.size())];
  if (!newest || !countsFor(newest->item, item) || newest->newestPossible < from) return Answer::No;
  return newest->known && *newest->known >= from ? Answer::Yes : Answer::Forgotten;
}

void ItemStarts::settle(uint64_t to, uint64_t itemReachedByAll) {
  assignItems(to);
  takeUpTo(itemReachedByAll);
}

void ItemStarts::forget(uint64_t oldestUseful, uint64_t next) {
  while (!settled_.empty() && settled_.front().newestPossible < oldestUseful) settled_.pop_front();
  if (thinned_ && thinned_->newest < oldestUseful) thinned_.reset();
  while (!open_.empty() && open_.front().base < oldestUseful) {
    Open& oldest = open_.front();
    oldest.starts &= ~words::below(static_cast<unsigned>((std::min)(oldestUseful - oldest.base, uint64_t{64})));
    if (oldest.starts != 0) break;
    open_.pop_front();
  }
  skipBeginsBefore(oldestOpenOr(next));
  newestIsUseful_ = newestIsUseful_ && newestOfAll_ >= oldestUseful;
}

uint64_t ItemStarts::oldestOpenOr(uint64_t next) const {
  if (thinned_) return thinned_->first();
  return open_.empty() ? next : oldestIn(open_.front().starts, open_.front().base);
}

void ItemStarts::takeUpTo(uint64_t item) {
  for (; !settled_.empty() && settled_.front().item <= item; settled_.pop_front()) take(settled_.front());
}

void ItemStarts::take(const Start& start) {
  std::optional<Start>& newest = newest_[static_cast<size_t>(start.item % newest_.size())];
  const std::optional<uint64_t> knownBefore =
      newest && countsFor(newest->item, start.item) ? newest->known : std::nullopt;
  newest = {start.item, start.known ? start.known : knownBefore, start.newestPossible};
  newestOfAll_ = start.newestPossible;
  newestIsUseful_ = true;
}

void ItemStarts::skipBeginsBefore(uint64_t sample) {
  for (; !begins_.empty() && begins_.front() < sample; begins_.pop_front()) ++itemsBefore_;
}

void ItemStarts::settleStart(std::optional<uint64_t> known, uint64_t newestPossible) {
  if (settled_.empty() || settled_.back().item != itemsBefore_) {
    settled_.push_back({itemsBefore_, known, newestPossible});
    return;
  }
  if (known) settled_.back().known = known;
  settled_.back().newestPossible = newestPossible;
}

void ItemStarts::assignItems(uint64_t to) {
  assignThinned(to);
  assignOpen(to);
}

void ItemStarts::assignThinned(uint64_t to) {
  while (thinned_ && thinned_->first() <= to) {
    skipBeginsBefore(thinned_->first());
    uint64_t last = (std::min)(to, thinned_->newest);
    if (!begins_.empty()) last = (std::min)(last, begins_.front());
    if (last == thinned_->newest) {
      settleStart(last, last);
      thinned_.reset();
      return;
    }
    settleStart(thinned_->oldest, last);
    thinned_->oldestPossible = last + 1;
    thinned_->oldest.reset();
  }
}

void ItemStarts::assignOpen(uint64_t to) {
  while (!open_.empty() && open_.front().base <= to) {
    Open& oldest = open_.front();
    const auto upTo = [&](uint64_t sample) {
      return words::below(static_cast<unsigned>((std::min)(sample - oldest.base, uint64_t{63})) + 1);
    };
    for (Word left = oldest.starts & upTo(to); left != 0;) {
      skipBeginsBefore(oldestIn(left, oldest.base));
      const Word sameItem = begins_.empty() ? left : left & upTo(begins_.front());
      const uint64_t newest = newestIn(sameItem, oldest.base);
      settleStart(newest, newest);
      left &= ~sameItem;
      oldest.starts &= ~sameItem;
    }
    if (oldest.starts != 0) return;
    open_.pop_front();
  }
}

}
