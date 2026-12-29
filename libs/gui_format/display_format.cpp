/*
 * SPDX-License-Identifier: MIT
 */

#include "display_format.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <limits>
#include <string>

namespace bitoscope::gui_format {

std::string formatWholePercent(std::uint64_t done, std::uint64_t total) {
  if (total == 0) {
    return "0 %";
  }
  if (done >= total) {
    return "100 %";
  }
  while (total > std::numeric_limits<std::uint64_t>::max() / 100) {
    done >>= 1;
    total >>= 1;
  }
  const std::uint64_t percent = total == 0 ? 0 : done * 100 / total;
  return std::format("{} %", (std::min)(percent, std::uint64_t{99}));
}

std::expected<std::uint32_t, std::string> parseIpv4(std::string_view text) {
  std::uint32_t address = 0;
  std::size_t pos = 0;
  for (int part = 0; part < 4; ++part) {
    if (part != 0) {
      if (pos >= text.size() || text[pos] != '.') {
        return std::unexpected(std::string("IPv4 address has four numbers separated by '.'"));
      }
      ++pos;
    }
    const std::size_t start = pos;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9' && pos - start < 4) {
      ++pos;
    }
    const std::size_t length = pos - start;
    if (length == 0) {
      return std::unexpected(std::format("number {} is missing or not decimal", part + 1));
    }
    if (length > 3) {
      return std::unexpected(std::format("number {} is larger than 255", part + 1));
    }
    if (length > 1 && text[start] == '0') {
      return std::unexpected(std::format("number {} has leading zero", part + 1));
    }
    unsigned value = 0;
    std::from_chars(text.data() + start, text.data() + pos, value);
    if (value > 255) {
      return std::unexpected(std::format("number {} is larger than 255", part + 1));
    }
    address = (address << 8) | value;
  }
  if (pos != text.size()) {
    return std::unexpected(std::string("IPv4 address has four numbers separated by '.'"));
  }
  return address;
}

}
