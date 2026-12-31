/*
 * SPDX-License-Identifier: MIT
 */

#include "config_text.h"

namespace bitoscope::gui_linux {

namespace {

std::optional<std::string_view> keyOfEveryLanguage(std::string_view key) {
  const std::size_t bracket = key.find('[');
  if (bracket == std::string_view::npos) {
    return key;
  }
  const bool marksFlagsNotLanguage = key.substr(bracket).starts_with("[$");
  return marksFlagsNotLanguage ? std::optional(key.substr(0, bracket)) : std::nullopt;
}

}

bool isSpace(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view trimmed(std::string_view text) {
  while (!text.empty() && isSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && isSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

std::optional<std::string_view> kdeConfigValue(std::string_view config, std::string_view group, std::string_view key) {
  bool inGroup = false;
  std::string_view last;
  while (!config.empty()) {
    const std::size_t newline = config.find('\n');
    const std::string_view line = trimmed(config.substr(0, newline));
    config.remove_prefix(newline == std::string_view::npos ? config.size() : newline + 1);
    if (line.empty() || line.front() == '#') {
      continue;
    }
    if (line.front() == '[') {
      inGroup = line.starts_with(group);
      continue;
    }
    const std::size_t equals = line.find('=');
    if (inGroup && equals != std::string_view::npos && keyOfEveryLanguage(trimmed(line.substr(0, equals))) == key) {
      last = trimmed(line.substr(equals + 1));
    }
  }
  return last.empty() ? std::nullopt : std::optional(last);
}

}
