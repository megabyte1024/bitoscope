/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <mutex>

namespace bitoscope::gui_linux {

class WakeGate {
 public:
  explicit WakeGate(std::function<void()> wake);
  WakeGate(const WakeGate&) = delete;
  WakeGate& operator=(const WakeGate&) = delete;

  void open();
  void close();
  void wake();

 private:
  std::mutex mutex_;
  bool open_ = false;
  std::function<void()> wake_;
};

}
