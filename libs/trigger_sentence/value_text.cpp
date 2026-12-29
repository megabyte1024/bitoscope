/*
 * SPDX-License-Identifier: MIT
 */

#include "value_text.h"

#include <format>

#include "numbers_as_text.h"

namespace bitoscope::trigger_sentence {

namespace {

constexpr uint32_t kMostDecimal = 9;

}

std::expected<uint32_t, std::string> parseValue(std::string_view text) {
  return display_text::parseCount(text, "value", 0, UINT32_MAX, display_text::WrittenAs::AnyBase)
      .transform([](uint64_t value) { return static_cast<uint32_t>(value); });
}

std::string valueText(uint32_t value) {
  return value <= kMostDecimal ? std::to_string(value) : std::format("0x{:X}", value);
}

}
