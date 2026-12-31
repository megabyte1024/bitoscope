/*
 * SPDX-License-Identifier: MIT
 */

#include "typed_numbers.h"

#include <format>
#include <limits>

#include "numbers_as_text.h"

namespace bitoscope::typed_text {

namespace {

constexpr std::uint64_t kMost = (std::numeric_limits<std::uint64_t>::max)();
constexpr std::string_view kGrouping = "digits are grouped only with ' (1'000'000)";
constexpr std::string_view kSpaces = " \t\r\n";

bool isSpace(char c) { return kSpaces.contains(c); }

std::string_view trimmed(std::string_view text) {
  const std::size_t first = text.find_first_not_of(kSpaces);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

struct Digits {
  std::string_view text;
  std::uint64_t base = 10;
};

constexpr std::uint64_t kNoDigit = 255;

std::uint64_t digitValue(char c) {
  if (c >= '0' && c <= '9') return static_cast<std::uint64_t>(c - '0');
  if (c >= 'a' && c <= 'f') return static_cast<std::uint64_t>(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return static_cast<std::uint64_t>(c - 'A' + 10);
  return kNoDigit;
}

Digits digitsWithBase(std::string_view text) {
  if (text.starts_with("0x") || text.starts_with("0X")) return {text.substr(2), 16};
  if (text.ends_with('h') || text.ends_with('H')) return {text.substr(0, text.size() - 1), 16};
  if (text.starts_with("0b") || text.starts_with("0B")) return {text.substr(2), 2};
  return {text, 10};
}

std::unexpected<std::string> notWhole(std::string_view name, WrittenAs written) {
  const std::string_view examples = written == WrittenAs::AnyBase ? ", such as 63 or 0x3F" : "";
  return std::unexpected(std::format("{} must be whole number{}", name, examples));
}

}

std::expected<TypedNumber, std::string> readNumber(std::string_view text, std::string_view name) {
  text = trimmed(text);
  if (text.empty()) return std::unexpected(std::format("{} is empty", name));
  TypedNumber number;
  if (text.front() == '-') {
    number.negative = true;
    text.remove_prefix(1);
  }
  bool space = false;
  std::size_t at = 0;
  for (; at < text.size(); ++at) {
    const char c = text[at];
    if (c == ',') {
      return std::unexpected(std::format("{} has ',': {}, decimal point is '.'", name, kGrouping));
    }
    if (isSpace(c)) {
      space = true;
      continue;
    }
    const bool digit = c >= '0' && c <= '9';
    if (!digit && c != '.' && c != '\'') break;
    if (space) return std::unexpected(std::format("{} has space inside number", name));
    if (c == '.') {
      if (number.point) return std::unexpected(std::format("{} has more than one decimal point", name));
      number.point = true;
    } else if (digit) {
      number.digits += c;
      if (number.point) ++number.decimals;
    }
  }
  number.unit = trimmed(text.substr(at));
  return number;
}

std::expected<std::uint64_t, NotWhole> timesPowerOfTen(const TypedNumber& number, int exponent) {
  std::string digits = number.digits;
  long long zeros = static_cast<long long>(exponent) - static_cast<long long>(number.decimals);
  for (; zeros < 0 && !digits.empty(); ++zeros) {
    if (digits.back() != '0') return std::unexpected(NotWhole::Finer);
    digits.pop_back();
  }
  std::uint64_t value = 0;
  const auto append = [&value](std::uint64_t digit) {
    if (value > (kMost - digit) / 10) return false;
    value = value * 10 + digit;
    return true;
  };
  for (const char c : digits) {
    if (!append(static_cast<std::uint64_t>(c - '0'))) return std::unexpected(NotWhole::TooLarge);
  }
  if (value == 0) return value;
  for (; zeros > 0; --zeros) {
    if (!append(0)) return std::unexpected(NotWhole::TooLarge);
  }
  return value;
}

std::expected<WholeNumber, std::string> readWholeNumber(std::string_view text, std::string_view name,
                                                        WrittenAs written) {
  text = trimmed(text);
  if (text.empty()) return std::unexpected(std::format("{} is empty", name));
  if (text.contains(',')) {
    return std::unexpected(std::format("{} has ',': {}, and number is whole", name, kGrouping));
  }
  WholeNumber number{.negative = text.front() == '-', .magnitude = 0};
  if (number.negative) text.remove_prefix(1);
  const Digits digits = written == WrittenAs::AnyBase ? digitsWithBase(text) : Digits{text, 10};
  bool any = false;
  for (const char c : digits.text) {
    if (c == '\'') continue;
    const std::uint64_t digit = digitValue(c);
    if (digit >= digits.base) return notWhole(name, written);
    any = true;
    if (number.magnitude && *number.magnitude > (kMost - digit) / digits.base) number.magnitude.reset();
    if (number.magnitude) number.magnitude = *number.magnitude * digits.base + digit;
  }
  if (!any) return notWhole(name, written);
  return number;
}

std::expected<std::uint64_t, std::string> parseCount(std::string_view text, std::string_view name,
                                                     std::uint64_t minimum, std::uint64_t maximum, WrittenAs written) {
  const auto number = readWholeNumber(text, name, written);
  if (!number) return std::unexpected(number.error());
  if (number->negative) return notWhole(name, written);
  if (!number->magnitude || *number->magnitude < minimum || *number->magnitude > maximum) {
    return std::unexpected(
        std::format("{} must be from {} to {}", name, display_text::withThousands(minimum), display_text::withThousands(maximum)));
  }
  return *number->magnitude;
}

}
