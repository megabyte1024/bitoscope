/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <string_view>

namespace bitoscope::gui_linux {

bool isSpace(char c);

std::string_view trimmed(std::string_view text);

std::optional<std::string_view> kdeConfigValue(std::string_view config, std::string_view group, std::string_view key);

}
