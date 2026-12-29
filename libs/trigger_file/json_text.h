/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace bitoscope::trigger_file {

struct TextProblem {
  std::optional<size_t> step;
  std::string text;
};

std::expected<nlohmann::ordered_json, TextProblem> parseJsonText(std::string_view text);

std::string writeJsonText(const nlohmann::ordered_json& object);

}
