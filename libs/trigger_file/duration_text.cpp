/*
 * SPDX-License-Identifier: MIT
 */

#include "duration_text.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <limits>
#include <ranges>

#include "message_text.h"
#include "numbers_as_text.h"
#include "typed_numbers.h"

namespace bitoscope::trigger_file {

namespace {

constexpr uint64_t kMost = (std::numeric_limits<uint64_t>::max)();
std::unexpected<std::string> refused(std::string_view text) { return std::unexpected(std::string(text)); }

std::unexpected<std::string> tooLong() {
  return refused(std::format("time is too long; at most {} h are possible",
                             display_text::withThousands(kMost / kTimeUnits.back().picoseconds)));
}

std::expected<uint64_t, std::string> picosecondsOf(const typed_text::TypedNumber& number, uint64_t unit) {
  const std::string_view digits = number.digits;
  const size_t whole = digits.size() - number.decimals;
  uint64_t count = 0;
  for (const char c : digits.substr(0, whole)) {
    const auto digit = static_cast<uint64_t>(c - '0');
    if (count > (kMost - digit) / 10) return tooLong();
    count = count * 10 + digit;
  }
  uint64_t part = 0;
  for (const char c : std::views::reverse(digits.substr(whole))) {
    const uint64_t scaled = static_cast<uint64_t>(c - '0') * unit + part;
    if (scaled % 10 != 0) return refused("time is finer than 1 ps");
    part = scaled / 10;
  }
  if (count > (kMost - part) / unit) return tooLong();
  return count * unit + part;
}

}

std::expected<trigger_row::Duration, std::string> parseDuration(std::string_view text) {
  const auto number = typed_text::readNumber(text, "time");
  if (!number) return std::unexpected(number.error());
  if (number->negative) return refused("time cannot be negative");
  if (number->digits.empty()) return refused("time needs number before unit, such as 5 ms");
  if (number->unit.empty()) return refused("time needs unit, such as 5 ms");
  const auto unit = std::ranges::find(kTimeUnits, number->unit, &TimeUnit::name);
  if (unit == kTimeUnits.end()) {
    return refused(std::format("'{}' is not unit of time; units are ps, ns, us, ms, s, min, h", shownText(number->unit)));
  }
  return picosecondsOf(*number, unit->picoseconds).transform([](uint64_t picoseconds) {
    return trigger_row::Duration{picoseconds};
  });
}

std::string durationText(trigger_row::Duration duration) {
  const uint64_t picoseconds = duration.picoseconds;
  if (picoseconds == 0) return "0 ns";
  for (const TimeUnit& unit : std::views::reverse(kTimeUnits)) {
    const bool onlyWhole = unit.name == "h" || unit.name == "min";
    if (onlyWhole) {
      if (picoseconds % unit.picoseconds == 0) {
        return std::format("{} {}", display_text::withThousands(picoseconds / unit.picoseconds), unit.name);
      }
    } else if (unit.picoseconds >= 1'000 && picoseconds >= unit.picoseconds) {
      const uint64_t thousandth = unit.picoseconds / 1'000;
      if (picoseconds % thousandth == 0) {
        return std::format("{} {}", display_text::formatFixed(picoseconds / thousandth, 3), unit.name);
      }
    }
  }
  return std::format("{} ps", display_text::withThousands(picoseconds));
}

}
