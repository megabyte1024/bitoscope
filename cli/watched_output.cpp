/*
 * SPDX-License-Identifier: MIT
 */

#include "watched_output.h"

namespace bitoscope::cli {

WatchedOutput::int_type WatchedOutput::overflow(int_type character) {
  if (traits_type::eq_int_type(character, traits_type::eof())) return traits_type::not_eof(character);
  const char text = traits_type::to_char_type(character);
  return xsputn(&text, 1) == 1 ? character : traits_type::eof();
}

std::streamsize WatchedOutput::xsputn(const char* text, std::streamsize length) {
  if (length == 0) return 0;
  const auto lock = status_.lock();
  status_.hideLocked();
  const std::streamsize put = to_->sputn(text, length);
  if (put != length) failed_.store(true, std::memory_order_relaxed);
  line_is_open_ = text[length - 1] != '\n';
  return put;
}

int WatchedOutput::sync() {
  const auto lock = status_.lock();
  const int synced = to_->pubsync();
  if (synced == -1) failed_.store(true, std::memory_order_relaxed);
  if (!line_is_open_) status_.showLocked();
  return synced;
}

}
