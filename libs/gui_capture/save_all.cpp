/*
 * SPDX-License-Identifier: MIT
 */

#include "save_all.h"

namespace bitoscope::gui_capture {

SaveAll::Step SaveAll::next(std::size_t unsaved, bool saving) {
  if (saving) return Step::Wait;
  if (unsaved == 0) return Step::Done;
  if (unsavedBefore_ && unsaved >= *unsavedBefore_) return Step::Failed;
  unsavedBefore_ = unsaved;
  return Step::SaveNext;
}

}
