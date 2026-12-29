/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include <system_clipboard.h>

namespace bitoscope::gui::win32 {

class Win32Clipboard final : public gui_clipboard::SystemClipboard {
 public:
  Win32Clipboard();
  ~Win32Clipboard() override;
  Win32Clipboard(const Win32Clipboard&) = delete;
  Win32Clipboard& operator=(const Win32Clipboard&) = delete;

  void read(Answer answer) override;
  void write(std::string text) override;
  void end();

 private:
  struct Jobs {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::function<void()>> waiting;
    bool busy = false;
    bool ends = false;
  };

  void add(std::function<void()> job);
  static void run(Jobs& jobs);

  std::shared_ptr<Jobs> jobs_;
};

}
