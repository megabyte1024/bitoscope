/*
 * SPDX-License-Identifier: MIT
 */

#include "pwm_text.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

#include "mul_div.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel::pwm {

namespace {

constexpr uint64_t kPicosecondsMilliHz = 1'000'000'000'000'000;
constexpr uint64_t kMillionthsOfPercent = 1'000'000;
constexpr uint32_t kDutyDecimals = 4;
constexpr uint32_t kMostDigits = 4;

struct Unit {
  uint64_t size;
  uint32_t decimals;
  std::string_view name;
};

constexpr std::array<Unit, 4> kTimes{{{1'000'000'000'000, 12, "s"},
                                      {1'000'000'000, 9, "ms"},
                                      {1'000'000, 6, "us"},
                                      {1, 3, "ns"}}};
constexpr std::array<Unit, 3> kFrequencies{{{1'000'000'000, 9, "MHz"}, {1'000'000, 6, "kHz"}, {1, 3, "Hz"}}};

uint64_t roundedFor(uint64_t value, uint64_t samples) {
  uint32_t digits = 1;
  for (uint64_t rest = samples / 10; rest != 0 && digits < kMostDigits; rest /= 10) ++digits;
  uint64_t limit = 1;
  for (uint32_t i = 0; i < digits; ++i) limit *= 10;
  uint64_t step = 1;
  while (value / step >= limit) step *= 10;
  return (value + step / 2) / step * step;
}

template <size_t N>
std::string inUnits(uint64_t value, const std::array<Unit, N>& units) {
  const auto unit = std::ranges::find_if(units, [value](const Unit& u) { return value >= u.size; });
  const Unit& chosen = unit == units.end() ? units.back() : *unit;
  return std::format("{} {}", display_text::formatFixed(value, chosen.decimals), chosen.name);
}

}

std::string timeText(uint64_t samples, uint64_t count, uint64_t rateMilliHz) {
  const uint64_t picoseconds = fixed_math::mulDivRound(samples, kPicosecondsMilliHz, count * rateMilliHz);
  return inUnits(roundedFor(picoseconds, samples / count), kTimes);
}

std::string dutyText(const Periods& periods) {
  const uint64_t duty = fixed_math::mulDivRound(periods.high, kMillionthsOfPercent, periods.total);
  return std::format("{} %",
                     display_text::formatFixed(roundedFor(duty, periods.total / periods.count), kDutyDecimals));
}

std::string signalText(const Periods& periods, uint64_t rateMilliHz) {
  const uint64_t milliHz = fixed_math::mulDivRound(periods.count, rateMilliHz, periods.total);
  std::string text = std::format("{}, {}, pulse {}", dutyText(periods),
                                 inUnits(roundedFor(milliHz, periods.total / periods.count), kFrequencies),
                                 timeText(periods.high, periods.count, rateMilliHz));
  if (periods.count > 1) text += std::format(", {} periods", display_text::withThousands(periods.count));
  return text;
}

}
