/*
 * SPDX-License-Identifier: MIT
 */

#include "driver_ends.h"

namespace bitoscope::gui_devices {

void DriverEnds::opened(std::uint64_t nowMs) {
  openedAtMs_ = nowMs;
  heldOff_ = false;
}

bool DriverEnds::endedAndMayStartAgain(std::uint64_t nowMs) {
  const bool ranWell = openedAtMs_ && nowMs - *openedAtMs_ >= kDriverRunsWellAfterMs;
  endsInARow_ = ranWell ? 1 : endsInARow_ + 1;
  openedAtMs_.reset();
  heldOff_ = true;
  return endsInARow_ < kDriverEndsInARow;
}

}
