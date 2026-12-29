/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <utility>

#include "row_spec.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

template <typename Change>
bool editRow(trigger_file::TriggerFile& trigger, Change change) {
  trigger_row::RowSpec changed = trigger.row;
  if (!change(changed) || changed == trigger.row) return false;
  trigger.row = std::move(changed);
  return true;
}

}
