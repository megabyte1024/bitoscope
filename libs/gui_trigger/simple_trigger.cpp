/*
 * SPDX-License-Identifier: MIT
 */

#include "simple_trigger.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

#include "row_from_matches.h"

namespace bitoscope::gui_trigger {

using namespace trigger_row;
using trigger::ChannelMatch;
using trigger::MatchType;

namespace {

MatchType typeOf(EdgeKind edge) {
  if (edge == EdgeKind::Rising) return MatchType::kRising;
  return edge == EdgeKind::Falling ? MatchType::kFalling : MatchType::kEdge;
}

MatchType typeOf(Level level) { return level == Level::Low ? MatchType::kZero : MatchType::kOne; }

}

std::optional<std::vector<ChannelMatch>> matchesOf(const RowSpec& row) {
  if (row.steps.empty()) return std::vector<ChannelMatch>{};
  RowSpec sorted = row;
  auto* plain = std::get_if<PlainStep>(&sorted.steps[0].kind);
  if (plain == nullptr) return std::nullopt;
  std::vector<std::pair<LineId, MatchType>> used;
  const auto take = [&](auto& items, auto value) {
    std::ranges::sort(items, {}, [](const auto& item) { return item.line; });
    for (const auto& item : items) used.push_back({item.line, typeOf(item.*value)});
  };
  if (auto* edge = std::get_if<EdgeStep>(plain)) {
    take(edge->edges, &LineEdge::kind);
    take(edge->other.levels, &LineLevel::level);
  } else if (auto* pattern = std::get_if<PatternStep>(plain)) {
    take(pattern->pattern.levels, &LineLevel::level);
  }
  std::ranges::sort(used, {}, &std::pair<LineId, MatchType>::first);

  std::vector<ChannelMatch> matches;
  std::vector<std::string> names(kMostDeviceChannel + 1);
  for (const auto& [line, type] : used) {
    if (line >= row.lines.size() || row.lines[line].deviceChannel > kMostDeviceChannel) return std::nullopt;
    const uint32_t channel = row.lines[line].deviceChannel;
    names[channel] = row.lines[line].name;
    matches.push_back({channel, type});
  }
  if (trigger::rowFromMatches(matches, names) != sorted) return std::nullopt;
  return matches;
}

}
