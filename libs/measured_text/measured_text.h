/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>

namespace bitoscope::measured_text {

std::string formatTime(std::uint64_t picoseconds);

std::string formatTimePs(std::int64_t picoseconds);

std::string formatExpectedTime(std::uint32_t seconds);

std::string formatFrequencyRounded(std::uint64_t milliHz, unsigned maxDecimals);

}
