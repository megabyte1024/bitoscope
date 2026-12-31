/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace bitoscope::typed_text {

struct TypedNumber {
  bool negative = false;
  bool point = false;
  std::string digits;
  std::size_t decimals = 0;
  std::string_view unit;
};

std::expected<TypedNumber, std::string> readNumber(std::string_view text, std::string_view name);

enum class NotWhole { Finer, TooLarge };

std::expected<std::uint64_t, NotWhole> timesPowerOfTen(const TypedNumber& number, int exponent);

enum class WrittenAs { Decimal, AnyBase };

struct WholeNumber {
  bool negative = false;
  std::optional<std::uint64_t> magnitude;
};

std::expected<WholeNumber, std::string> readWholeNumber(std::string_view text, std::string_view name,
                                                        WrittenAs written = WrittenAs::Decimal);

std::expected<std::uint64_t, std::string> parseCount(std::string_view text, std::string_view name,
                                                     std::uint64_t minimum, std::uint64_t maximum,
                                                     WrittenAs written = WrittenAs::Decimal);

}
