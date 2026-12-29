/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>

namespace bitoscope::cli {

class RunStop {
 public:
  static constexpr std::chrono::milliseconds kLookEvery{50};

  explicit RunStop(std::function<bool()> interrupted = {}, std::function<void()> clear_interrupt = {},
                   std::chrono::milliseconds look_every = kLookEvery, std::function<bool()> nobody_reads = {});
  ~RunStop();
  RunStop(const RunStop&) = delete;
  RunStop& operator=(const RunStop&) = delete;

  bool requested();
  std::string_view reason() const;
  std::stop_token token() const;
  bool waitFor(std::chrono::milliseconds most) const;
  void forget();

 private:
  std::stop_source current() const;
  bool interrupted() const { return interrupted_ && interrupted_(); }
  bool nobodyReads() const { return nobody_reads_ && nobody_reads_(); }

  const std::function<bool()> interrupted_;
  const std::function<void()> clear_interrupt_;
  const std::function<bool()> nobody_reads_;
  mutable std::mutex mutex_;
  std::stop_source stop_;
  std::jthread watcher_;
};

}
