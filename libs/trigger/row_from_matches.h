/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <string>

#include "row_spec.h"
#include "channel_match.h"

namespace bitoscope::trigger {

trigger_row::RowSpec rowFromMatches(std::span<const ChannelMatch> matches,
                                    std::span<const std::string> channelNames = {});

}
