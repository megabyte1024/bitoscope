/*
 * SPDX-License-Identifier: MIT
 */

#include "item_lanes.h"

#include <algorithm>
#include <format>

namespace bitoscope::trigger_row {

using trigger_items::DecodedItem;
using trigger_items::SourceNews;

ItemLanes::ItemLanes(const std::vector<BoundSource>& sources) {
  for (const BoundSource& source : sources) sources_.push_back({.name = source.name});
}

LaneId ItemLanes::laneOf(const BoundDecodedStep& step) {
  const auto known = std::ranges::find_if(lanes_, [&](const Lane& lane) {
    return lane.source == step.source && lane.row == step.items.row;
  });
  const auto id = static_cast<LaneId>(known - lanes_.begin());
  if (known != lanes_.end()) return id;
  Lane lane{.source = step.source, .row = step.items.row, .rowName = {}};
  for (const auto& row : step.vocabulary.rows) {
    if (row.id == lane.row) lane.rowName = row.name;
  }
  lanes_.push_back(std::move(lane));
  return id;
}

std::optional<std::string> ItemLanes::hear(std::span<const SourceNews> news) {
  if (news.empty()) return std::nullopt;
  if (news.size() != sources_.size()) {
    return std::format("trigger got news of {} decoders, not of {}", news.size(), sources_.size());
  }
  for (Lane& lane : lanes_) {
    for (const DecodedItem& item : news[lane.source].items) {
      if (item.row != lane.row) continue;
      if (auto broken = add(lane, item)) return broken;
    }
  }
  for (size_t i = 0; i < sources_.size(); ++i) {
    sources_[i].knownTo = (std::max)(sources_[i].knownTo, news[i].knownTo);
    sources_[i].laterItemsBeginAt = (std::max)(sources_[i].laterItemsBeginAt, news[i].laterItemsBeginAt);
  }
  return std::nullopt;
}

std::optional<std::string> ItemLanes::add(Lane& lane, const DecodedItem& item) const {
  const Source& source = sources_[lane.source];
  if (item.end < source.knownTo || item.begin < source.laterItemsBeginAt) {
    return std::format("decoder '{}' tells row '{}' too late for trigger", source.name, lane.rowName);
  }
  if (item.end < lane.lastEnd || item.begin < lane.lastBegin || item.end < item.begin) {
    return std::format("decoder '{}' tells row '{}' out of order", source.name, lane.rowName);
  }
  lane.lastBegin = item.begin;
  lane.lastEnd = item.end;
  lane.items.push_back(item);
  return std::nullopt;
}

size_t ItemLanes::slowest() const {
  return static_cast<size_t>(std::ranges::min_element(sources_, {}, &Source::knownTo) - sources_.begin());
}

uint64_t ItemLanes::laterItemsBeginAt(LaneId id, uint64_t sample) const {
  const Lane& lane = lanes_[id];
  const auto later = std::ranges::find_if(lane.items, [&](const DecodedItem& item) { return item.end >= sample; });
  if (later != lane.items.end()) return later->begin;
  return (std::max)(lane.lastBegin, sources_[lane.source].laterItemsBeginAt);
}

void ItemLanes::forgetEndingBefore(uint64_t sample) {
  for (Lane& lane : lanes_) {
    while (!lane.items.empty() && lane.items.front().end < sample) lane.items.pop_front();
  }
}

size_t ItemLanes::bytes() const {
  size_t bytes = 0;
  for (const Lane& lane : lanes_) bytes += lane.items.bytes();
  return bytes;
}

}
