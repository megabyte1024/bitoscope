/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "saved_triggers.h"
#include "session_decoders.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

class SessionFollower {
 public:
  bool follow(trigger_file::TriggerFile& trigger, TriggerHome& home, DecoderLinks& links,
              std::span<const SessionDecoder> decoders, std::span<const std::string> laneNames);

 private:
  struct Followed {
    trigger_file::TriggerFile trigger;
    TriggerHome home;
    DecoderLinks links;
    std::vector<SessionDecoder> decoders;
    std::vector<std::string> laneNames;
  };

  std::optional<Followed> followed_;
};

}
