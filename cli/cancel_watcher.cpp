/*
 * SPDX-License-Identifier: MIT
 */

#include "cancel_watcher.h"

#include <utility>

namespace bitoscope::cli {

CancelWatcher::CancelWatcher(std::function<bool()> interrupted, std::atomic<bool>& cancel,
                             std::chrono::milliseconds check_every)
    : thread_([this, interrupted = std::move(interrupted), &cancel, check_every](std::stop_token stop) {
        std::unique_lock lock(mutex_);
        while (!stop.stop_requested()) {
          if (interrupted()) {
            cancel.store(true, std::memory_order_relaxed);
            return;
          }
          stopped_.wait_for(lock, stop, check_every, [] { return false; });
        }
      }) {}

CancelWatcher::~CancelWatcher() {
  thread_.request_stop();
  thread_.join();
}

}
