/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <vector>

#include "channel_match.h"
#include "row_spec.h"

namespace bitoscope::gui_trigger {

std::optional<std::vector<trigger::ChannelMatch>> matchesOf(const trigger_row::RowSpec& row);

}
