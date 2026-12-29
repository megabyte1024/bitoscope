/*
 * SPDX-License-Identifier: MIT
 */

#include "decoded_sentence.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <variant>
#include <vector>

#include "item_text.h"
#include "message_text.h"
#include "numbers_as_text.h"

namespace bitoscope::trigger_sentence {

using display_text::withThousands;
using namespace trigger_items;

namespace {

constexpr uint32_t kMostRepeated = 3;
constexpr std::string_view kMissing = "...";

class ItemWords {
 public:
  ItemWords(const Vocabulary& vocabulary, const i18n::Translator& translator)
      : vocabulary_(vocabulary), translator_(translator) {}

  std::string item(const ItemEntry& entry) const {
    if (entry.kinds.empty()) return condition(entry.value);
    const Kind* kind = vocabulary_.kind(entry.kinds.front());
    const std::string name = kind == nullptr ? std::string() : kind->name;
    if (entry.value.test == Test::Any) return name;
    return trf("{0} {1}", name, condition(entry.value));
  }

  std::string entries(const std::vector<ItemEntry>& entries) const {
    std::string text;
    for (const ItemEntry& entry : entries) {
      const std::string one = item(entry);
      if (entry.count > kMostRepeated) {
        append(text, trf("{0} times {1}", entry.count, one));
        continue;
      }
      for (uint32_t i = 0; i < entry.count; ++i) append(text, one);
    }
    return text;
  }

  std::string number(const NumberEntry& number, std::string_view kind) const {
    const uint32_t n = number.items;
    std::string text = number.isSigned ? trfn("signed number from {0} item", "signed number from {0} items", n, n)
                                       : trfn("number from {0} item", "number from {0} items", n, n);
    const bool lowFirst = !number.highFirst && number.items > 1;
    if (!kind.empty()) text = trf("{0} ({1})", text, kind);
    if (lowFirst) text = trf("{0}, low item first,", text);
    return trf("{0} {1}", text, limits(number));
  }

 private:
  const char* tr(const char* text) const { return translator_.tr(text); }

  template <typename... Args>
  std::string trf(const char* format, const Args&... args) const {
    return translator_.format(format, args...);
  }

  template <typename... Args>
  std::string trfn(const char* one, const char* many, uint64_t n, const Args&... args) const {
    return translator_.formatN(one, many, static_cast<unsigned long>(n), args...);
  }

  void append(std::string& text, const std::string& one) const {
    text = text.empty() ? one : trf("{0}, {1}", text, one);
  }

  std::string condition(const Condition& condition) const {
    const std::string low = valueText(condition.low, condition.unknown, condition.digits);
    std::string text;
    switch (condition.test) {
      case Test::Any:
        return tr("any");
      case Test::Below:
        return trf("below {0}", low);
      case Test::Above:
        return trf("above {0}", low);
      case Test::Is:
        text = low;
        break;
      case Test::Range:
        text = trf("{0} to {1}", low, valueText(condition.high, 0, condition.digits));
        break;
    }
    return condition.inverted ? trf("not {0}", text) : text;
  }

  std::string limits(const NumberEntry& number) const {
    const std::string low = numberText(number.low);
    if (number.test == NumberTest::Below) return trf("below {0}", low);
    if (number.test == NumberTest::Above) return trf("above {0}", low);
    if (number.low == number.high) return number.inverted ? trf("not equal to {0}", low) : trf("equal to {0}", low);
    const std::string range = trf("{0} to {1}", low, numberText(number.high));
    return number.inverted ? trf("not {0}", range) : range;
  }

  const Vocabulary& vocabulary_;
  const i18n::Translator& translator_;
};

std::string whole(std::string_view decoder, std::string_view row, std::string_view items, uint64_t number,
                  uint64_t every, const i18n::Translator& translator) {
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  const std::string sender = decoder.empty() ? std::string(row) : std::format("{} {}", decoder, row);
  std::string text = trf("{0} sends {1}", sender, items);
  if (number == 0) return text;
  if (every != 0) {
    return trf("{0} as item {1} or every {2} items after it", text, withThousands(number), withThousands(every));
  }
  if (number == 1) return trf("{0} as first item", text);
  return trf("{0} as item {1}", text, withThousands(number));
}

std::string shownOrMissing(std::string_view text) {
  return text.empty() ? std::string(kMissing) : trigger_file::shownText(text);
}

}

std::string decodedWords(std::string_view decoder, const ItemStepRule& rule, const Vocabulary& vocabulary,
                         const i18n::Translator& translator) {
  const auto row = std::ranges::find(vocabulary.rows, rule.row, &decode::AnnotationRow::id);
  const ItemWords words(vocabulary, translator);
  std::string items;
  if (const auto* number = std::get_if<NumberEntry>(&rule.wanted)) {
    const Kind* kind = number->kinds.empty() ? nullptr : vocabulary.kind(number->kinds.front());
    items = words.number(*number, kind == nullptr ? std::string_view() : std::string_view(kind->name));
  } else {
    items = words.entries(std::get<std::vector<ItemEntry>>(rule.wanted));
  }
  return whole(decoder, row == vocabulary.rows.end() ? std::string_view() : std::string_view(row->name), items,
               rule.number, rule.every, translator);
}

std::string decodedWords(std::string_view decoder, const AskedItems& asked, const i18n::Translator& translator) {
  std::string items;
  if (const auto* number = std::get_if<AskedNumber>(&asked.wanted)) {
    items = ItemWords({}, translator).number(number->limits, trigger_file::shownText(number->kind));
  } else {
    items = askedText(std::get<std::vector<std::string>>(asked.wanted));
  }
  if (decoder == kMissing && asked.row.empty()) {
    return whole({}, kMissing, items, asked.number, asked.every, translator);
  }
  return whole(decoder, shownOrMissing(asked.row), items, asked.number, asked.every, translator);
}

std::string itemWords(const ItemEntry& entry, const Vocabulary& vocabulary, const i18n::Translator& translator) {
  return ItemWords(vocabulary, translator).item(entry);
}

std::string numberLimits(const NumberEntry& number, const i18n::Translator& translator) {
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  const std::string low = numberText(number.low);
  if (number.test == NumberTest::Below) return trf("< {0}", low);
  if (number.test == NumberTest::Above) return trf("> {0}", low);
  if (number.low == number.high) return number.inverted ? trf("is not {0}", low) : trf("is {0}", low);
  const std::string high = numberText(number.high);
  return number.inverted ? trf("not {0} to {1}", low, high) : trf("{0} to {1}", low, high);
}

std::string beginningWords(const AskedItems& asked, const i18n::Translator& translator) {
  const auto tr = [&](const char* text) { return translator.tr(text); };
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  if (asked.number == 0) return {};
  const std::string at = withThousands(asked.number);
  if (asked.every != 0) return trf("item {0}, every {1}", at, withThousands(asked.every));
  return asked.number == 1 ? std::string(tr("first item")) : trf("item {0}", at);
}

std::string askedText(const std::vector<std::string>& items, std::string_view between) {
  std::string text;
  for (const std::string& item : items) text += std::format("{}{}", text.empty() ? "" : between, shownOrMissing(item));
  return text.empty() ? std::string(kMissing) : text;
}

}
