/*
 * SPDX-License-Identifier: MIT
 */

#include "row_from_matches.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace bitoscope::trigger {

namespace {

using trigger_row::EdgeKind;
using trigger_row::Level;

std::optional<Level> levelOf(MatchType type) {
  if (type == MatchType::kZero) return Level::Low;
  if (type == MatchType::kOne) return Level::High;
  return std::nullopt;
}

EdgeKind edgeOf(MatchType type) {
  if (type == MatchType::kRising) return EdgeKind::Rising;
  if (type == MatchType::kFalling) return EdgeKind::Falling;
  return EdgeKind::Either;
}

std::string channelName(std::span<const std::string> names, uint32_t channel) {
  if (channel < names.size() && !names[channel].empty()) return names[channel];
  return std::format("D{}", channel);
}

std::vector<trigger_row::Line> linesOf(std::span<const ChannelMatch> matches, std::span<const std::string> names) {
  std::vector<std::string> wanted;
  for (const ChannelMatch& match : matches) wanted.push_back(channelName(names, match.device_channel));
  std::vector<trigger_row::Line> lines;
  for (size_t i = 0; i < matches.size(); ++i) {
    const uint32_t channel = matches[i].device_channel;
    std::string name = wanted[i];
    if (std::ranges::count(wanted, wanted[i]) > 1) name = std::format("{} {}", name, channel);
    while (std::ranges::find(lines, name, &trigger_row::Line::name) != lines.end()) {
      name = std::format("{} {}", name, channel);
    }
    lines.push_back({std::move(name), channel});
  }
  return lines;
}

}

trigger_row::RowSpec rowFromMatches(std::span<const ChannelMatch> matches, std::span<const std::string> channelNames) {
  std::vector<ChannelMatch> used;
  std::ranges::copy_if(matches, std::back_inserter(used),
                       [](const ChannelMatch& match) { return match.type != MatchType::kNone; });
  trigger_row::RowSpec row;
  if (used.empty()) return row;
  row.lines = linesOf(used, channelNames);
  trigger_row::EdgeStep edges;
  for (trigger_row::LineId line = 0; line < used.size(); ++line) {
    const MatchType type = used[line].type;
    if (const auto level = levelOf(type)) {
      edges.other.levels.push_back({line, *level});
    } else {
      edges.edges.push_back({line, edgeOf(type)});
    }
  }
  trigger_row::Step step;
  if (edges.edges.empty()) {
    step.kind = trigger_row::PlainStep{
        trigger_row::PatternStep{std::move(edges.other), trigger_row::PatternRule::Is, {}, {}}};
  } else {
    step.kind = trigger_row::PlainStep{std::move(edges)};
  }
  row.steps.push_back(std::move(step));
  return row;
}

}
