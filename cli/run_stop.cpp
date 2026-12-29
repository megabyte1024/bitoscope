/*
 * SPDX-License-Identifier: MIT
 */

#include "run_stop.h"

#include <utility>

namespace bitoscope::cli {

namespace {

bool stoppedWithin(const std::stop_token& stop, std::chrono::milliseconds most) {
  std::mutex mutex;
  std::unique_lock lock(mutex);
  std::condition_variable_any stopped;
  stopped.wait_for(lock, stop, most, [] { return false; });
  return stop.stop_requested();
}

}

RunStop::RunStop(std::function<bool()> interrupted, std::function<void()> clear_interrupt,
                 std::chrono::milliseconds look_every, std::function<bool()> nobody_reads)
    : interrupted_(std::move(interrupted)),
      clear_interrupt_(std::move(clear_interrupt)),
      nobody_reads_(std::move(nobody_reads)) {
  if (!interrupted_ && !nobody_reads_) return;
  watcher_ = std::jthread([this, look_every](const std::stop_token& ended) {
    while (!stoppedWithin(ended, look_every)) (void)requested();
  });
}

RunStop::~RunStop() = default;

std::stop_source RunStop::current() const {
  const std::lock_guard lock(mutex_);
  return stop_;
}

bool RunStop::requested() {
  std::stop_source stop = current();
  if (!stop.stop_requested() && (interrupted() || nobodyReads())) stop.request_stop();
  return stop.stop_requested();
}

std::string_view RunStop::reason() const {
  return nobodyReads() && !interrupted() ? "interrupted (output could not be written)" : "interrupted (Ctrl+C)";
}

std::stop_token RunStop::token() const { return current().get_token(); }

bool RunStop::waitFor(std::chrono::milliseconds most) const { return stoppedWithin(token(), most); }

void RunStop::forget() {
  if (clear_interrupt_) clear_interrupt_();
  const std::lock_guard lock(mutex_);
  stop_ = std::stop_source();
}

}
