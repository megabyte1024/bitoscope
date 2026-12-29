/*
 * SPDX-License-Identifier: MIT
 */

#include "option_text_buffers.h"

#include <algorithm>
#include <format>

namespace bitoscope::gui_decode {

OptionTextBuffer& optionTextBuffer(OptionTextBuffers& buffers, std::span<const DecoderConfig> configs,
                                   std::size_t index, std::string_view option, std::string_view value) {
  auto [it, inserted] = buffers.try_emplace(optionFieldName(configs[index], option));
  if (inserted) {
    const std::size_t n = (std::min)(value.size(), it->second.size() - 1);
    std::copy_n(value.begin(), n, it->second.begin());
    it->second[n] = '\0';
  }
  return it->second;
}

std::string optionFieldName(const DecoderConfig& config, std::string_view option) {
  return std::format("{}/{}", config.id(), option);
}

bool ofDecoderInUse(std::string_view fieldName, std::span<const DecoderConfig> configs) {
  const std::string_view id = fieldName.substr(0, fieldName.rfind('/'));
  return std::ranges::any_of(configs, [&](const DecoderConfig& c) { return c.id() == id; });
}

}
