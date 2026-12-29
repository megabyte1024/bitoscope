/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "bound_row.h"
#include "kept_queue.h"
#include "source_news.h"

namespace bitoscope::trigger_row {

using LaneId = size_t;

class ItemLanes {
 public:
  explicit ItemLanes(const std::vector<BoundSource>& sources);

  LaneId laneOf(const BoundDecodedStep& step);

  std::optional<std::string> hear(std::span<const trigger_items::SourceNews> news);
  uint64_t knownTo() const { return sources_[slowest()].knownTo; }
  const std::string& slowestName() const { return sources_[slowest()].name; }

  const KeptQueue<trigger_items::DecodedItem>& waiting(LaneId lane) const { return lanes_[lane].items; }
  uint64_t laterItemsBeginAt(LaneId lane, uint64_t sample) const;
  void forgetEndingBefore(uint64_t sample);
  void letGo() { lanes_.clear(); }

  size_t bytes() const;

 private:
  struct Source {
    std::string name;
    uint64_t knownTo = 0;
    uint64_t laterItemsBeginAt = 0;
  };
  struct Lane {
    uint32_t source = 0;
    uint32_t row = 0;
    std::string rowName;
    KeptQueue<trigger_items::DecodedItem> items{};
    uint64_t lastBegin = 0;
    uint64_t lastEnd = 0;
  };

  size_t slowest() const;
  std::optional<std::string> add(Lane& lane, const trigger_items::DecodedItem& item) const;

  std::vector<Source> sources_;
  std::vector<Lane> lanes_;
};

}
