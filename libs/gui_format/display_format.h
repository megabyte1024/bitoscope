/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace bitoscope::gui_format {

std::string formatWholePercent(std::uint64_t done, std::uint64_t total);

std::expected<std::uint32_t, std::string> parseIpv4(std::string_view text);

}
