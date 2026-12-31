/*
 * SPDX-License-Identifier: MIT
 */

#include "length_text.h"
#include "typed_numbers.h"

#include <format>
#include <limits>
#include <optional>

#include <capture_plan.h>
#include <mul_div.h>
#include <numbers_as_text.h>

namespace bitoscope::gui_capture {

namespace {

using typed_text::TypedNumber;

constexpr uint64_t kMost = (std::numeric_limits<uint64_t>::max)();
constexpr std::string_view kSpaces = " \t\r\n";

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

std::unexpected<std::string> refused(std::string_view why) { return std::unexpected(std::string(why)); }

std::unexpected<std::string> tooLarge() { return refused("length does not fit in 64 bits"); }

std::unexpected<std::string> notAllowed(char c) {
  return refused(
      std::format("length has '{}': only digits, suffix k, m or g and unit s, ms, us or ns are allowed", c));
}

std::optional<int> suffixExponent(char c) {
  switch (lower(c)) {
    case 'k': return 3;
    case 'm': return 6;
    case 'g': return 9;
    default: return std::nullopt;
  }
}

std::expected<uint64_t, std::string> samplesIn(const TypedNumber& number) {
  if (number.negative) return notAllowed('-');
  int exponent = 0;
  if (!number.unit.empty()) {
    const auto suffix = suffixExponent(number.unit.front());
    if (!suffix) return notAllowed(number.unit.front());
    exponent = *suffix;
    if (const size_t next = number.unit.find_first_not_of(kSpaces, 1); next != std::string_view::npos) {
      const char c = number.unit[next];
      if (suffixExponent(c)) return refused(std::format("length has '{}' after its suffix", c));
      return notAllowed(c);
    }
  }
  if (number.digits.empty()) return refused("length has no digits");
  const auto samples = typed_text::timesPowerOfTen(number, exponent);
  if (samples) return *samples;
  if (samples.error() == typed_text::NotWhole::Finer) return refused("length is not whole number of samples");
  return tooLarge();
}

struct TimeUnit {
  uint64_t perSecond = 1;
  std::string_view before;
};

std::optional<TimeUnit> timeUnitAtEndOf(std::string_view text) {
  if (text.empty() || lower(text.back()) != 's') return std::nullopt;
  text.remove_suffix(1);
  if (text.empty()) return TimeUnit{1, text};
  uint64_t perSecond = 1;
  switch (lower(text.back())) {
    case 'm': perSecond = 1'000; break;
    case 'u': perSecond = 1'000'000; break;
    case 'n': perSecond = 1'000'000'000; break;
    default: return TimeUnit{1, text};
  }
  text.remove_suffix(1);
  return TimeUnit{perSecond, text};
}

std::expected<uint64_t, std::string> samplesDuring(const TypedNumber& number, uint64_t perSecond,
                                                   uint64_t sampleRateMilliHz) {
  if (number.negative) return refused("length has '-' before its unit");
  if (!number.unit.empty()) return refused(std::format("length has '{}' before its unit", number.unit.front()));
  if (number.digits.empty()) return refused("length has no digits");
  constexpr int kAsTyped = 0;
  const auto count = typed_text::timesPowerOfTen(number, kAsTyped);
  if (!count) return tooLarge();
  if (*count == 0) return refused("length is zero");
  if (sampleRateMilliHz == 0) return refused("length in time needs sample rate");
  const auto samples = fixed_math::mulDivCeil(*count, sampleRateMilliHz, 1'000 * perSecond);
  if (!samples) return tooLarge();
  return *samples;
}

std::expected<uint64_t, std::string> samplesOf(std::string_view text, uint64_t sampleRateMilliHz) {
  const auto time = timeUnitAtEndOf(text.substr(0, text.find_last_not_of(kSpaces) + 1));
  if (time && time->before.contains('.') && !time->before.contains(',')) {
    return refused("length in time must be whole number; for less use smaller unit, such as 500 ms");
  }
  if (time && time->before.find_first_not_of(kSpaces) == std::string_view::npos) return refused("length has no digits");
  const auto number = typed_text::readNumber(time ? time->before : text, "length");
  if (!number) return std::unexpected(number.error());
  if (time) return samplesDuring(*number, time->perSecond, sampleRateMilliHz);
  const auto samples = samplesIn(*number);
  if (samples && *samples == 0) return refused("length is zero");
  return samples;
}

}

std::expected<uint64_t, std::string> parseLength(std::string_view text, uint64_t sampleRateMilliHz) {
  const auto samples = samplesOf(text, sampleRateMilliHz);
  const uint64_t longest = sampleRateMilliHz == 0 ? kMost : capture::longestCaptureSamples(sampleRateMilliHz);
  if (samples && *samples > longest) {
    return refused(std::format("length is longer than {} days: at this sample rate at most {} samples",
                               capture::kLongestCaptureDays, display_text::withThousands(longest)));
  }
  return samples;
}

}
