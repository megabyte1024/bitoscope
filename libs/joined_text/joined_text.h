/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <string>
#include <string_view>

namespace bitoscope::joined_text {

std::string joined(std::span<const std::string> parts, std::string_view between = ", ");
std::string joinedInRanges(std::span<const std::string> parts);

}
