/*
 * SPDX-License-Identifier: MIT
 */

#include "typed_path.h"

#include <string>

namespace bitoscope::typed_text {

std::filesystem::path pathOf(std::string_view utf8) { return std::u8string(utf8.begin(), utf8.end()); }

}
