/*
 * SPDX-License-Identifier: MIT
 */

#include "session_follower.h"

#include <algorithm>

namespace bitoscope::gui_trigger {

bool SessionFollower::follow(trigger_file::TriggerFile& trigger, TriggerHome& home, DecoderLinks& links,
                             std::span<const SessionDecoder> decoders, std::span<const std::string> laneNames) {
  const bool same = followed_ && followed_->trigger == trigger && followed_->home == home &&
                    followed_->links == links && std::ranges::equal(followed_->decoders, decoders) &&
                    std::ranges::equal(followed_->laneNames, laneNames);
  if (same) return false;
  const bool decodersFollowed = followDecoders(trigger, home, links, decoders);
  const bool lanesFollowed = followLanes(trigger, home, laneNames);
  followed_ = Followed{trigger, home, links, {decoders.begin(), decoders.end()}, {laneNames.begin(), laneNames.end()}};
  return decodersFollowed || lanesFollowed;
}

}
