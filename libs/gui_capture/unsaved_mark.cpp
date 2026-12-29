/*
 * SPDX-License-Identifier: MIT
 */

#include "unsaved_mark.h"

#include <algorithm>
#include <format>

namespace bitoscope::gui_capture {

bool windowUnsavedMark(std::span<const ClosingPanel> panels) {
  return std::ranges::any_of(panels, [](const ClosingPanel& panel) { return panel.unsaved != 0; });
}

std::string windowTitleText(std::string_view base, bool unsaved) {
  return unsaved ? std::format("* {}", base) : std::string(base);
}

}
