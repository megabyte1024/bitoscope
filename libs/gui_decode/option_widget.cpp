/*
 * SPDX-License-Identifier: MIT
 */

#include "option_widget.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <limits>

#include "decoder_labels.h"
#include "numbers_as_text.h"
#include "option_text.h"
#include "spec_display.h"
#include "typed_numbers.h"

namespace bitoscope::gui_decode {

namespace decode = bitoscope::decode;
namespace display_text = bitoscope::display_text;

namespace {

bool isDigits(std::string_view s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool isNumeric(std::string_view s) {
  if (!s.empty() && (s.front() == '+' || s.front() == '-')) s.remove_prefix(1);
  const std::size_t dot = s.find('.');
  if (dot == std::string_view::npos) return isDigits(s);
  return isDigits(s.substr(0, dot)) && isDigits(s.substr(dot + 1));
}

std::string_view trimmed(std::string_view s) {
  while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
  while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
  return s;
}

}

OptionWidget widgetFor(const decode::OptionSpec& spec) {
  OptionWidget widget;
  for (const decode::AllowedValue& allowed : spec.allowed_values) {
    if (std::ranges::find(spec.unsupported_values, allowed.value) == spec.unsupported_values.end()) {
      widget.choices.push_back(allowed.value);
    }
  }
  if (!widget.choices.empty()) {
    const auto offered = [&](std::string_view v) {
      return std::find(widget.choices.begin(), widget.choices.end(), v) != widget.choices.end();
    };
    if (spec.type == decode::OptionType::String && widget.choices.size() == 2 && offered("yes") && offered("no")) {
      widget.kind = WidgetKind::Checkbox;
      return widget;
    }
    const bool steps = spec.type == decode::OptionType::Integer && widget.choices.size() >= 2 &&
                       widget.choices.size() <= kSliderMaxSteps &&
                       std::all_of(widget.choices.begin(), widget.choices.end(), isNumeric);
    if (steps) {
      widget.kind = WidgetKind::Slider;
    } else {
      widget.kind = widget.choices.size() <= kRadioMaxChoices && widget.choices.size() >= 2 ? WidgetKind::Radio
                                                                                            : WidgetKind::Dropdown;
    }
    return widget;
  }
  if (!spec.allowed_values.empty()) return widget;
  if (spec.type == decode::OptionType::Integer && spec.min && spec.max && *spec.min <= *spec.max) {
    widget.min = spec.min;
    widget.max = spec.max;
    const uint64_t span = static_cast<uint64_t>(*spec.max) - static_cast<uint64_t>(*spec.min);
    widget.kind = span < kSliderMaxSteps ? WidgetKind::Slider : WidgetKind::NumberBox;
  }
  return widget;
}

std::optional<std::size_t> choiceIndex(const OptionWidget& widget, std::string_view text) {
  auto it = std::find(widget.choices.begin(), widget.choices.end(), text);
  if (it == widget.choices.end()) {
    it = std::find(widget.choices.begin(), widget.choices.end(), decode::canonicalOptionText(text));
  }
  if (it == widget.choices.end()) return std::nullopt;
  return static_cast<std::size_t>(it - widget.choices.begin());
}

std::string optionValueText(const decode::OptionSpec& spec, std::string_view value) {
  const auto allowed = std::ranges::find(spec.allowed_values, value, &decode::AllowedValue::value);
  return allowed == spec.allowed_values.end() ? std::string(value) : decode::displayOf(*allowed);
}

std::optional<bool> checkboxState(std::string_view text) {
  if (text == "yes") return true;
  if (text == "no") return false;
  return std::nullopt;
}

std::string checkboxText(bool checked) { return checked ? "yes" : "no"; }

std::string groupedIntegerText(std::string_view text) {
  const auto number = typed_text::readWholeNumber(text, "value");
  if (!number || !number->magnitude) return std::string(text);
  return std::format("{}{}", number->negative ? "-" : "", display_text::withThousands(*number->magnitude));
}

std::expected<std::string, std::string> clampedIntegerText(const decode::OptionSpec& spec, std::string_view text) {
  std::string_view typed = trimmed(text);
  if (typed.starts_with('+')) typed.remove_prefix(1);
  const auto number = typed_text::readWholeNumber(typed, "value");
  if (!number) return std::unexpected(number.error());

  constexpr int64_t kMax = std::numeric_limits<int64_t>::max();
  constexpr int64_t kMin = std::numeric_limits<int64_t>::min();
  constexpr uint64_t kTooLarge = uint64_t{kMax} + 1;
  const uint64_t magnitude = (std::min)(number->magnitude.value_or(kTooLarge), kTooLarge);
  int64_t value = kMin;
  if (magnitude != kTooLarge) {
    value = number->negative ? -static_cast<int64_t>(magnitude) : static_cast<int64_t>(magnitude);
  } else if (!number->negative) {
    value = kMax;
  }

  if (spec.min && spec.max && *spec.min > *spec.max) return std::to_string(value);
  if (spec.min && value < *spec.min) value = *spec.min;
  if (spec.max && value > *spec.max) value = *spec.max;
  return std::to_string(value);
}

FieldLine channelLine(const decode::ChannelSpec& spec) {
  return {decode::displayOf(spec), spec.required, channelTooltip(spec)};
}

FieldLine optionLine(const decode::OptionSpec& spec) {
  return {decode::displayOf(spec), false, optionTooltip(spec)};
}

}
