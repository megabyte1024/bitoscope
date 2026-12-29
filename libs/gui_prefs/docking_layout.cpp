/*
 * SPDX-License-Identifier: MIT
 */

#include "docking_layout.h"

namespace bitoscope::gui_prefs {

namespace {

constexpr std::string_view kWindowHead = "[Window][";

std::string_view windowOf(std::string_view section) {
  std::string_view head = section.substr(0, section.find('\n'));
  if (!head.starts_with(kWindowHead) || !head.ends_with(']')) return {};
  head.remove_prefix(kWindowHead.size());
  head.remove_suffix(1);
  return head;
}

}

std::string layoutWithoutWindows(std::string_view layout, const std::function<bool(std::string_view window)>& isGone) {
  std::string out;
  while (!layout.empty()) {
    const size_t next = layout.find("\n[");
    const std::string_view section = layout.substr(0, next == std::string_view::npos ? next : next + 1);
    const std::string_view window = windowOf(section);
    if (window.empty() || !isGone(window)) out += section;
    layout.remove_prefix(section.size());
  }
  return out;
}

}
