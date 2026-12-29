/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <streambuf>

#include "terminal_line.h"

namespace bitoscope::cli {

class WatchedOutput final : public std::streambuf {
 public:
  WatchedOutput(std::streambuf* to, TerminalLine& status) : to_(to), status_(status) {}
  bool failed() const { return failed_.load(std::memory_order_relaxed); }

 protected:
  int_type overflow(int_type character) override;
  std::streamsize xsputn(const char* text, std::streamsize length) override;
  int sync() override;

 private:
  std::streambuf* to_;
  TerminalLine& status_;
  bool line_is_open_ = false;
  std::atomic<bool> failed_{false};
};

}
