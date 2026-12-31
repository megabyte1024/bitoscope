/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <saved_triggers.h>
#include <trigger_history.h>
#include <trigger_json.h>

#include <cstdint>

#include "trigger_card.h"

namespace bitoscope::gui {

struct EditedTrigger {
  trigger_file::TriggerFile trigger;
  gui_trigger::TriggerHome home;
  gui_trigger::TriggerHistory history;
  TriggerViewState view;

  std::uint64_t loads = 0;
  bool writing = false;

  bool hasUnsavedChanges() const { return gui_trigger::hasUnsavedChanges(trigger, home); }
  std::uint64_t overtakeOlderLoads() { return ++loads; }
};

}
