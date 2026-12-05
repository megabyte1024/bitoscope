/*
 * SPDX-License-Identifier: MIT
 */

#include "poll_waker.h"

#include <chrono>

namespace bitoscope::cli {

void PollWaker::wake() {
  {
    std::lock_guard lock(mutex_);
    pending_ = true;
  }
  woken_.notify_all();
}

void PollWaker::sleepFor(uint64_t ms) {
  std::unique_lock lock(mutex_);
  woken_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return pending_; });
  pending_ = false;
}

}
