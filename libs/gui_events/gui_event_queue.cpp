/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_event_queue.h"

#include <utility>

namespace bitoscope::gui_events {

void GuiEventQueue::setWakeCallback(std::function<void()> wake) {
  std::lock_guard<std::mutex> lock(mutex_);
  wake_ = std::move(wake);
}

void GuiEventQueue::wakeWithNothingToTell() {
  post([] {});
}

void GuiEventQueue::post(std::function<void()> work) {
  add([work = std::move(work)](const Listeners&) { work(); });
}

void GuiEventQueue::add(Event event) {
  std::function<void()> wake;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(std::move(event));
    wake = wake_;
  }
  posted_.notify_all();
  if (wake) {
    wake();
  }
}

std::size_t GuiEventQueue::drainInto(const Listeners& listeners) {
  std::deque<Event> taken;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    taken.swap(queue_);
  }
  for (Event& event : taken) {
    event(listeners);
  }
  return taken.size();
}

void GuiEventQueue::waitForEvent(std::chrono::milliseconds limit) {
  std::unique_lock<std::mutex> lock(mutex_);
  posted_.wait_for(lock, limit, [this] { return !queue_.empty(); });
}

std::size_t GuiEventQueue::pendingCountForTest() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return queue_.size();
}

}
