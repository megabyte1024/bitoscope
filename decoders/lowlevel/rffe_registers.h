/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

std::string_view rffeRegisterName(uint32_t address);

std::string rffeRegisterWords(uint32_t address, uint8_t value);

}
