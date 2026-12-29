/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>
#include <string_view>

namespace bitoscope::decode {

struct OptionSpec;

std::string canonicalOptionText(std::string_view text);

std::expected<std::string, std::string> acceptedOptionText(const OptionSpec& spec, const std::string& text);

}
