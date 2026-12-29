/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace bitoscope::gui_prefs {

std::string layoutWithoutWindows(std::string_view layout, const std::function<bool(std::string_view window)>& isGone);

}
