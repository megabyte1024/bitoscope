/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <channel_match.h>

namespace bitoscope::waveform_view {

trigger::MatchType toggleChannelTrigger(trigger::MatchType current, trigger::MatchType clicked);

}
