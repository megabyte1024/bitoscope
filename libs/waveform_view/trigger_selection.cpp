/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_selection.h"

namespace bitoscope::waveform_view {

trigger::MatchType toggleChannelTrigger(trigger::MatchType current, trigger::MatchType clicked) {
  return current == clicked ? trigger::MatchType::kNone : clicked;
}

}
