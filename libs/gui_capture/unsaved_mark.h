/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <string>
#include <string_view>

#include "close_flow.h"

namespace bitoscope::gui_capture {

bool windowUnsavedMark(std::span<const ClosingPanel> panels);

std::string windowTitleText(std::string_view base, bool unsaved);

}
