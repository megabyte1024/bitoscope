/*
 * SPDX-License-Identifier: MIT
 */

#include "joined_text.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

namespace bitoscope::joined_text {

namespace {

constexpr std::string_view kDigits = "0123456789";

std::string_view takeText(std::string_view& rest) {
  const std::string_view text = rest.substr(0, rest.find_first_of(kDigits));
  rest.remove_prefix(text.size());
  return text;
}

std::optional<uint64_t> takeNumber(std::string_view& rest) {
  uint64_t number = 0;
  const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), number);
  if (error != std::errc{}) return std::nullopt;
  rest.remove_prefix(static_cast<size_t>(end - rest.data()));
  return number;
}

bool numbersRunOn(std::string_view before, std::string_view after) {
  bool anyNumber = false;
  while (true) {
    if (takeText(before) != takeText(after)) return false;
    if (before.empty() || after.empty()) return anyNumber && before.empty() && after.empty();
    const auto number = takeNumber(before);
    const auto next = takeNumber(after);
    if (!number || !next || *next - *number != 1) return false;
    anyNumber = true;
  }
}

}

std::string joined(std::span<const std::string> parts, std::string_view between) {
  std::string text;
  for (const std::string& part : parts) {
    if (&part != &parts.front()) text += between;
    text += part;
  }
  return text;
}

std::string joinedInRanges(std::span<const std::string> parts) {
  constexpr size_t kFewestInRange = 3;
  std::vector<std::string> shown;
  for (size_t first = 0; first < parts.size();) {
    size_t last = first;
    while (last + 1 < parts.size() && numbersRunOn(parts[last], parts[last + 1])) ++last;
    if (last - first + 1 >= kFewestInRange) {
      shown.push_back(std::format("{} to {}", parts[first], parts[last]));
    } else {
      shown.insert(shown.end(), parts.begin() + static_cast<std::ptrdiff_t>(first),
                   parts.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    }
    first = last + 1;
  }
  return joined(shown);
}

}
