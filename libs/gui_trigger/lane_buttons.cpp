/*
 * SPDX-License-Identifier: MIT
 */

#include "lane_buttons.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "row_from_matches.h"
#include "simple_trigger.h"

namespace bitoscope::gui_trigger {

using trigger::ChannelMatch;
using trigger::MatchType;

namespace {

bool setRow(trigger_file::TriggerFile& trigger, std::vector<ChannelMatch> matches,
            std::span<const std::string> laneNames) {
  std::ranges::sort(matches, {}, &ChannelMatch::device_channel);
  trigger_row::RowSpec row = trigger::rowFromMatches(matches, laneNames);
  if (row == trigger.row) return false;
  trigger.row = std::move(row);
  return true;
}

}

bool setLaneButton(trigger_file::TriggerFile& trigger, uint32_t channel, MatchType type,
                   std::span<const std::string> laneNames) {
  auto matches = matchesOf(trigger.row);
  if (!matches || channel > trigger_row::kMostDeviceChannel) return false;
  std::erase_if(*matches, [&](const ChannelMatch& match) { return match.device_channel == channel; });
  if (type != MatchType::kNone) matches->push_back({channel, type});
  return setRow(trigger, std::move(*matches), laneNames);
}

bool dropLaneButtonsFrom(trigger_file::TriggerFile& trigger, uint32_t channelCount,
                         std::span<const std::string> laneNames) {
  auto matches = matchesOf(trigger.row);
  if (!matches) return false;
  if (std::erase_if(*matches, [&](const ChannelMatch& match) { return match.device_channel >= channelCount; }) == 0) {
    return false;
  }
  return setRow(trigger, std::move(*matches), laneNames);
}

}
