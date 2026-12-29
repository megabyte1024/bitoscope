/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitoscope::decode {

struct DecoderSpec {
  std::string name;
  std::vector<std::pair<std::string, std::string>> settings;
  bool operator==(const DecoderSpec&) const = default;
};

std::expected<DecoderSpec, std::string> parseDecoderSpec(std::string_view text);

std::string specText(const DecoderSpec& spec);
std::string settingsText(const DecoderSpec& spec);

bool fitsSpecValue(std::string_view text);
bool fitsSpecKey(std::string_view text);

}
