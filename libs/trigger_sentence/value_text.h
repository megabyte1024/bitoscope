/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace bitoscope::trigger_sentence {

std::expected<uint32_t, std::string> parseValue(std::string_view text);

std::string valueText(uint32_t value);

}
