/*
 * SPDX-License-Identifier: MIT
 */

#include "terminal_line.h"

#include <algorithm>
#include <format>

namespace bitoscope::cli {

void TerminalLine::draw(std::string_view text) {
  const std::lock_guard lock(mutex_);
  const std::size_t width = (std::max)(on_screen_, text.size());
  putLocked(std::format("\r{:<{}}", text, width));
  on_screen_ = width;
  text_ = text;
}

void TerminalLine::clear() {
  const std::lock_guard lock(mutex_);
  hideLocked();
  text_.clear();
}

void TerminalLine::hideLocked() {
  if (on_screen_ == 0) return;
  putLocked(std::format("\r{:{}}\r", "", on_screen_));
  on_screen_ = 0;
}

void TerminalLine::showLocked() {
  if (text_.empty() || on_screen_ != 0) return;
  putLocked(std::format("\r{}", text_));
  on_screen_ = text_.size();
}

void TerminalLine::putLocked(std::string_view text) {
  (void)terminal_->sputn(text.data(), static_cast<std::streamsize>(text.size()));
  (void)terminal_->pubsync();
}

}
