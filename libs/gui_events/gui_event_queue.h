/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>

#include "gui_event_handlers.h"

namespace bitoscope::gui_events {

class GuiEventQueue {
 public:
  using Event = std::function<void(const GuiEventHandlers& handlers)>;

  void post(Event event);
  void wakeWithNothingToTell();

  std::size_t drain(const GuiEventHandlers& handlers);

  void waitForEvent(std::chrono::milliseconds limit);

  void setWakeCallback(std::function<void()> wake);

  std::size_t pendingCountForTest() const;

 private:
  mutable std::mutex mutex_;
  std::condition_variable posted_;
  std::deque<Event> queue_;
  std::function<void()> wake_;
};

}
