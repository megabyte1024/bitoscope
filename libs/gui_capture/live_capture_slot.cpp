/*
 * SPDX-License-Identifier: MIT
 */

#include "live_capture_slot.h"

#include <utility>

namespace bitoscope::gui_capture {

void LiveCaptureSlot::set(std::shared_ptr<bitoscope::capture::CaptureSession> session) {
  std::shared_ptr<bitoscope::capture::CaptureSession> destroyedAfterUnlock;
  std::lock_guard lock(mutex_);
  destroyedAfterUnlock = std::exchange(session_, std::move(session));
  ++generation_;
}

LiveCaptureSlot::View LiveCaptureSlot::view() {
  std::unique_lock lock(mutex_);
  auto session = session_;
  const uint64_t generation = generation_;
  return View(std::move(lock), std::move(session), generation);
}

}
