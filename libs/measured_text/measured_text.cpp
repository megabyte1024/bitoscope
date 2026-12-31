/*
 * SPDX-License-Identifier: MIT
 */

#include "measured_text.h"

#include <algorithm>
#include <format>

#include "magnitude.h"
#include "numbers_as_text.h"

namespace bitoscope::measured_text {

std::string formatTime(std::uint64_t picoseconds) {
  struct Unit {
    std::uint64_t ps;
    unsigned decimals;
    const char* name;
  };
  static constexpr Unit kUnits[] = {
    {1'000'000'000'000, 12, "s"}, {1'000'000'000, 9, "ms"}, {1'000'000, 6, "us"}, {1'000, 3, "ns"}};
  if (picoseconds == 0) return "0 s";
  for (const Unit& unit : kUnits) {
    if (picoseconds >= unit.ps) return std::format("{} {}", display_text::formatFixed(picoseconds, unit.decimals), unit.name);
  }
  return std::format("{} ps", picoseconds);
}

std::string formatTimePs(std::int64_t picoseconds) {
  if (picoseconds >= 0) return formatTime(static_cast<std::uint64_t>(picoseconds));
  return std::format("-{}", formatTime(display_text::magnitudeOf(picoseconds)));
}

std::string formatExpectedTime(std::uint32_t seconds) {
  constexpr std::uint32_t kLongestInSeconds = 119;
  if (seconds <= kLongestInSeconds) return std::format("{} s", seconds);
  const std::uint64_t minutes = (std::uint64_t{seconds} + 59) / 60;
  return std::format("{} min", display_text::withThousands(minutes));
}

std::string formatFrequencyRounded(std::uint64_t milliHz, unsigned maxDecimals) {
  struct Unit {
    std::uint64_t milliHz;
    unsigned decimals;
    const char* name;
  };
  static constexpr Unit kUnits[] = {{1'000'000'000'000, 12, "GHz"},
                                    {1'000'000'000, 9, "MHz"},
                                    {1'000'000, 6, "kHz"},
                                    {1'000, 3, "Hz"},
                                    {1, 0, "mHz"}};
  if (milliHz == 0) {
    return "0 Hz";
  }
  std::size_t u = 0;
  while (milliHz < kUnits[u].milliHz) {
    ++u;
  }
  for (;;) {
    const unsigned decimals = (std::min)(maxDecimals, kUnits[u].decimals);
    std::uint64_t step = kUnits[u].milliHz;
    for (unsigned i = 0; i < decimals; ++i) {
      step /= 10;
    }
    std::uint64_t q = milliHz / step;
    if ((milliHz % step) * 2 >= step) {
      ++q;
    }
    std::uint64_t thousand = 1000;
    for (unsigned i = 0; i < decimals; ++i) {
      thousand *= 10;
    }
    if (q >= thousand && u > 0) {
      --u;
      continue;
    }
    return std::format("{} {}", display_text::formatFixed(q, decimals), kUnits[u].name);
  }
}

}
