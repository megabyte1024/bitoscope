/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <mutex>
#include <streambuf>
#include <string>
#include <string_view>

namespace bitoscope::cli {

class TerminalLine {
 public:
  explicit TerminalLine(std::streambuf* terminal) : terminal_(terminal) {}
  TerminalLine(const TerminalLine&) = delete;
  TerminalLine& operator=(const TerminalLine&) = delete;

  void draw(std::string_view text);
  void clear();

  [[nodiscard]] std::unique_lock<std::mutex> lock() { return std::unique_lock(mutex_); }
  void hideLocked();
  void showLocked();

 private:
  void putLocked(std::string_view text);

  std::streambuf* terminal_;
  std::mutex mutex_;
  std::string text_;
  std::size_t on_screen_ = 0;
};

}
