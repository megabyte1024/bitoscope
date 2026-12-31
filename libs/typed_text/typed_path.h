/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <string_view>

namespace bitoscope::typed_text {

std::filesystem::path pathOf(std::string_view utf8);

}
