/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>
#include <string_view>

namespace bitoscope::gui_test_input {

std::expected<std::string, std::string> pipeNameForToken(std::string_view token);

}
