/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kept_queue.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

inline constexpr size_t kMostOpenStartWords = size_t{1} << 18;

class ItemStarts {
 public:
  explicit ItemStarts(uint64_t every, size_t mostOpenWords = kMostOpenStartWords);

  void add(words::Word starts, uint64_t base);
  void itemBegins(uint64_t begin) {
    begins_.push_back(begin);
    newestBegin_ = begin;
  }
  uint64_t items() const { return itemsBefore_ + begins_.size(); }

  enum class Answer { No, Yes, Forgotten };
  bool countsFor(uint64_t firstItem, uint64_t item) const;
  Answer hasStart(uint64_t from, uint64_t to, uint64_t item);

  void settle(uint64_t to, uint64_t itemReachedByAll);
  void forget(uint64_t oldestUseful, uint64_t next);

  bool empty() const { return !thinned_ && open_.empty() && settled_.empty() && !newestIsUseful_; }
  size_t keptBytes() const {
    return open_.bytes() + settled_.bytes() + begins_.bytes() + newest_.size() * sizeof(newest_.front());
  }

 private:
  struct Open {
    uint64_t base;
    words::Word starts;
  };
  struct Start {
    uint64_t item = 0;
    std::optional<uint64_t> known;
    uint64_t newestPossible = 0;
  };
  struct Thinned {
    uint64_t oldestPossible = 0;
    std::optional<uint64_t> oldest;
    uint64_t newest = 0;

    uint64_t first() const { return oldest.value_or(oldestPossible); }
  };

  void thinOldest();
  void assignItems(uint64_t to);
  void assignThinned(uint64_t to);
  void assignOpen(uint64_t to);
  void settleStart(std::optional<uint64_t> known, uint64_t newestPossible);
  void takeUpTo(uint64_t item);
  void take(const Start& start);
  void skipBeginsBefore(uint64_t sample);
  uint64_t oldestOpenOr(uint64_t next) const;

  uint64_t every_;
  size_t mostOpenWords_;
  std::optional<Thinned> thinned_;
  KeptQueue<Open> open_;
  KeptQueue<Start> settled_;
  KeptQueue<uint64_t> begins_;
  uint64_t itemsBefore_ = 0;
  uint64_t newestBegin_ = 0;
  std::vector<std::optional<Start>> newest_;
  uint64_t newestOfAll_ = 0;
  bool newestIsUseful_ = false;
};

}
