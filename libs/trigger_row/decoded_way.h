/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "bound_row.h"
#include "item_lanes.h"
#include "item_matcher.h"
#include "item_starts.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

class DecodedWay {
 public:
  DecodedWay(const BoundDecodedStep& step, LaneId lane, words::Limits limits, bool completesAtRun);

  void step(uint64_t base, words::Words previous, words::Words broken, const ItemLanes& lanes, words::OutWords out);
  bool open() const { return !starts_.empty(); }
  bool forgotNeededStart() const { return forgotNeededStart_; }
  size_t keptBytes() const { return starts_.keptBytes(); }

 private:
  bool completes(const trigger_items::Completion& completion, words::Word broken, uint64_t base);
  void forget(uint64_t next, uint64_t laterItemsBeginAt);

  LaneId lane_;
  words::Limits limits_;
  bool completesAtRun_;
  trigger_items::ItemMatcher matcher_;
  ItemStarts starts_;
  uint64_t lastBroken_ = 0;
  bool forgotNeededStart_ = false;
  std::vector<trigger_items::Taken> taken_;
};

}
