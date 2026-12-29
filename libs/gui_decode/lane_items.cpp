/*
 * SPDX-License-Identifier: MIT
 */

#include "lane_items.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "annotation_groups.h"
#include "item_order.h"

namespace bitoscope::gui_decode {

namespace {

using annotation_groups::AnnotationGroups;

size_t firstEndingFrom(const AnnotationGroups& groups, size_t group, uint64_t sample) {
  size_t low = 0;
  size_t high = groups.groupSize(group);
  while (low < high) {
    const size_t middle = low + (high - low) / 2;
    if (groups.maxEndThrough(group, middle) >= sample) {
      high = middle;
    } else {
      low = middle + 1;
    }
  }
  return low;
}

}

LaneItems::LaneItems(const std::shared_ptr<const DecodedAnnotations>& annotations, std::vector<uint32_t> rows)
    : annotations_(annotations), rows_(std::move(rows)) {}

std::expected<trigger_items::SourceNews, std::string> LaneItems::itemsEndingIn(uint64_t firstSample,
                                                                               uint64_t samples) const {
  const std::shared_ptr<const DecodedAnnotations> held = annotations_.lock();
  if (!held) return std::unexpected(std::string("lane was decoded again"));
  const AnnotationGroups& groups = held->groups();
  const uint64_t end = firstSample + samples;
  trigger_items::SourceNews news;
  news.laterItemsBeginAt = std::numeric_limits<uint64_t>::max();
  annotation_groups::AnnotationReader reader(groups);
  for (size_t g = 0; g < groups.groupCount(); ++g) {
    if (!std::ranges::contains(rows_, groups.groupRow(g))) continue;
    const size_t size = groups.groupSize(g);
    for (size_t i = firstEndingFrom(groups, g, firstSample); i < size; ++i) {
      const auto [begin, length] = reader.span(g, i);
      if (begin >= end) break;
      if (begin + length >= firstSample && begin + length < end) {
        news.items.push_back({begin, begin + length, groups.groupRow(g), groups.groupClass(g), reader.value(g, i)});
      }
    }
    if (const size_t later = firstEndingFrom(groups, g, end); later < size) {
      news.laterItemsBeginAt = (std::min)(news.laterItemsBeginAt, reader.begin(g, later));
    }
  }
  std::ranges::sort(news.items, trigger_items::comesBefore);
  return news;
}

}
