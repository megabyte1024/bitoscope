/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "channel_match.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

bool setLaneButton(trigger_file::TriggerFile& trigger, uint32_t channel, trigger::MatchType type,
                   std::span<const std::string> laneNames);

bool dropLaneButtonsFrom(trigger_file::TriggerFile& trigger, uint32_t channelCount,
                         std::span<const std::string> laneNames);

}
