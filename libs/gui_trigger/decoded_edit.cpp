/*
 * SPDX-License-Identifier: MIT
 */

#include "decoded_edit.h"

#include <algorithm>
#include <format>
#include <limits>
#include <utility>
#include <variant>
#include <vector>

#include "edit_row.h"
#include "item_matcher.h"
#include "item_text.h"
#include "numbers_as_text.h"
#include "step_access.h"

namespace bitoscope::gui_trigger {

using trigger_file::TriggerFile;
using namespace trigger_items;
using trigger_row::DecodedStep;
using trigger_row::RowSpec;

namespace {

NumberEntry firstNumber() { return {.items = 2, .test = NumberTest::Above, .low = 0}; }
constexpr uint64_t kFirstItemNumber = 2;
constexpr uint64_t kFirstEvery = 2;
constexpr int64_t kLeast = (std::numeric_limits<int64_t>::min)();
constexpr int64_t kMost = (std::numeric_limits<int64_t>::max)();

template <typename Change>
bool editAsked(TriggerFile& trigger, const StepPlace& place, Change change) {
  return editRow(trigger, [&](RowSpec& row) {
    trigger_row::PlainStep* plain = plainIn(row, place);
    auto* step = plain != nullptr ? std::get_if<DecodedStep>(plain) : nullptr;
    return step != nullptr && change(step->items);
  });
}

std::string cleaned(std::string_view text) {
  std::string clean(text);
  std::ranges::replace_if(clean, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; }, ' ');
  const size_t first = clean.find_first_not_of(' ');
  if (first == std::string::npos) return {};
  return clean.substr(first, clean.find_last_not_of(' ') - first + 1);
}

bool isValue(std::string_view text) {
  return !text.empty() && text.find_first_not_of("0123456789abcdefABCDEF?") == std::string_view::npos;
}

}

std::string itemsLine(const AskedItems& asked) {
  const auto* texts = std::get_if<std::vector<std::string>>(&asked.wanted);
  std::string line;
  if (texts == nullptr) return line;
  const std::string_view between = std::ranges::all_of(*texts, isValue) ? " " : ", ";
  for (const std::string& text : *texts) line += std::format("{}{}", line.empty() ? "" : between, text);
  return line;
}

Beginning beginningOf(const AskedItems& asked) {
  if (asked.every != 0) return Beginning::EveryItems;
  if (asked.number == 0) return Beginning::AnyItem;
  return asked.number == 1 ? Beginning::FirstItem : Beginning::ItemNumber;
}

bool setDecodedRow(TriggerFile& trigger, const StepPlace& place, std::string_view row) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    asked.row = row;
    return true;
  });
}

bool setAskedItems(TriggerFile& trigger, const StepPlace& place, std::string_view text) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    std::string typed = cleaned(text);
    if (typed == itemsLine(asked) && !std::holds_alternative<AskedNumber>(asked.wanted)) return false;
    std::vector<std::string> texts;
    if (!typed.empty()) texts.push_back(std::move(typed));
    asked.wanted = std::move(texts);
    return true;
  });
}

bool setBeginning(TriggerFile& trigger, const StepPlace& place, Beginning beginning) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    switch (beginning) {
      case Beginning::AnyItem:
        asked.number = 0;
        break;
      case Beginning::FirstItem:
        asked.number = 1;
        break;
      case Beginning::ItemNumber:
        asked.number = (std::max)(asked.number, kFirstItemNumber);
        break;
      case Beginning::EveryItems:
        asked.number = (std::max)(asked.number, uint64_t{1});
        if (asked.every == 0) asked.every = kFirstEvery;
        return true;
    }
    asked.every = 0;
    return true;
  });
}

bool setItemNumber(TriggerFile& trigger, const StepPlace& place, uint64_t number) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    if (number == 0 || number > kMostItemNumber) return false;
    asked.number = number;
    return true;
  });
}

bool setEvery(TriggerFile& trigger, const StepPlace& place, uint64_t every) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    if (every == 0 || every > kMostEvery || beginningOf(asked) != Beginning::EveryItems) return false;
    asked.every = every;
    return true;
  });
}

bool askForNumber(TriggerFile& trigger, const StepPlace& place) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    if (std::holds_alternative<AskedNumber>(asked.wanted)) return false;
    asked.wanted = AskedNumber{firstNumber()};
    return true;
  });
}

bool askForItems(TriggerFile& trigger, const StepPlace& place) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    if (!std::holds_alternative<AskedNumber>(asked.wanted)) return false;
    asked.wanted = std::vector<std::string>{};
    return true;
  });
}

bool setAskedNumber(TriggerFile& trigger, const StepPlace& place, const AskedNumber& number) {
  return editAsked(trigger, place, [&](AskedItems& asked) {
    if (!std::holds_alternative<AskedNumber>(asked.wanted)) return false;
    asked.wanted = number;
    return true;
  });
}

NumberChoice numberChoice(const NumberEntry& limits) {
  if (limits.test == NumberTest::Below) return {ValueRule::Below, limits.low, 0};
  if (limits.test == NumberTest::Above) return {ValueRule::Above, limits.low, 0};
  if (limits.low == limits.high) return {limits.inverted ? ValueRule::IsNot : ValueRule::Is, limits.low, 0};
  return {limits.inverted ? ValueRule::NotFromTo : ValueRule::FromTo, limits.low, limits.high};
}

NumberEntry withChoice(NumberEntry limits, const NumberChoice& choice) {
  const bool range = choice.rule == ValueRule::FromTo || choice.rule == ValueRule::NotFromTo;
  limits.test = choice.rule == ValueRule::Below   ? NumberTest::Below
                : choice.rule == ValueRule::Above ? NumberTest::Above
                                                  : NumberTest::Range;
  limits.inverted = choice.rule == ValueRule::IsNot || choice.rule == ValueRule::NotFromTo;
  limits.low = choice.first;
  limits.high = range ? choice.second : limits.test == NumberTest::Range ? choice.first : 0;
  return limits;
}

NumberEntry withRule(NumberEntry limits, ValueRule rule) {
  NumberChoice choice = numberChoice(limits);
  const auto isRange = [](ValueRule one) { return one == ValueRule::FromTo || one == ValueRule::NotFromTo; };
  if (isRange(rule) && !isRange(choice.rule)) {
    if (choice.first == kMost) --choice.first;
    choice.second = choice.first + 1;
  }
  choice.rule = rule;
  return withChoice(std::move(limits), choice);
}

std::expected<int64_t, std::string> parseNumber(std::string_view typed) {
  const auto number = display_text::readWholeNumber(typed, "number", display_text::WrittenAs::AnyBase);
  if (!number) return std::unexpected(number.error());
  const uint64_t most = static_cast<uint64_t>(kMost) + (number->negative ? 1 : 0);
  if (!number->magnitude || *number->magnitude > most) {
    return std::unexpected(std::format("number must be from {} to {}", numberText(kLeast), numberText(kMost)));
  }
  return static_cast<int64_t>(number->negative ? 0 - *number->magnitude : *number->magnitude);
}

}
