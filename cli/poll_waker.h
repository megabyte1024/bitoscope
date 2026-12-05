/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace bitoscope::cli {

class PollWaker {
 public:
  void wake();
  void sleepFor(uint64_t ms);

 private:
  std::mutex mutex_;
  std::condition_variable woken_;
  bool pending_ = false;
};

}
