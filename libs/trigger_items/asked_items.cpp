/*
 * SPDX-License-Identifier: MIT
 */

#include "asked_items.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>

#include "item_matcher.h"
#include "item_text.h"
#include "numbers_as_text.h"

namespace bitoscope::trigger_items {

namespace {

using Problem = std::optional<std::string>;

Problem problemWithText(std::string_view what, std::string_view text) {
  const auto beginsCharacter = [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; };
  if (static_cast<size_t>(std::ranges::count_if(text, beginsCharacter)) > kMostAskedCharacters) {
    return std::format("{} is longer than {} characters", what, display_text::withThousands(kMostAskedCharacters));
  }
  const auto isControl = [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; };
  if (std::ranges::any_of(text, isControl)) return std::format("{} has control character", what);
  return std::nullopt;
}

Problem problemWithTexts(const std::vector<std::string>& texts) {
  if (texts.empty()) return "nothing to wait for";
  if (texts.size() > kMostItems) return "more than 256 items";
  for (size_t i = 0; i < texts.size(); ++i) {
    const std::string what = std::format("item {}", i + 1);
    if (auto problem = problemWithText(what, texts[i])) return problem;
    if (texts[i].find_first_not_of(" ,") == std::string::npos) return std::format("{} is empty", what);
  }
  return std::nullopt;
}

Problem problemWith(const AskedItems& asked) {
  if (asked.row.empty()) return "row is missing";
  if (auto problem = problemWithText("row", asked.row)) return problem;
  if (auto problem = startProblem(asked.number, asked.every)) return problem;
  const auto* number = std::get_if<AskedNumber>(&asked.wanted);
  if (number == nullptr) return problemWithTexts(std::get<std::vector<std::string>>(asked.wanted));
  if (auto problem = problemWithText("kind", number->kind)) return problem;
  return numberProblem(number->limits);
}

std::expected<std::vector<ItemEntry>, std::string> entriesOf(const std::vector<std::string>& texts,
                                                             const Vocabulary& vocabulary, uint32_t row) {
  std::vector<ItemEntry> entries;
  for (size_t i = 0; i < texts.size(); ++i) {
    auto read = parseItems(texts[i], vocabulary, row);
    if (!read) return std::unexpected(std::format("item {}: {}", i + 1, read.error().message));
    entries.insert(entries.end(), read->begin(), read->end());
  }
  return entries;
}

}

bool AskedNumber::operator==(const AskedNumber& other) const {
  const NumberEntry& one = limits;
  const NumberEntry& two = other.limits;
  if (kind != other.kind || one.items != two.items || one.highFirst != two.highFirst || one.isSigned != two.isSigned ||
      one.test != two.test || one.low != two.low) {
    return false;
  }
  return one.test != NumberTest::Range || (one.high == two.high && one.inverted == two.inverted);
}

std::expected<void, std::string> checkAsked(const AskedItems& asked) {
  if (auto problem = problemWith(asked)) return std::unexpected(std::move(*problem));
  return {};
}

std::expected<ItemStepRule, std::string> ruleOf(const AskedItems& asked, const Vocabulary& vocabulary) {
  if (auto checked = checkAsked(asked); !checked) return std::unexpected(std::move(checked.error()));
  const auto row = rowNamed(vocabulary, asked.row);
  if (!row) return std::unexpected(row.error());
  ItemStepRule rule{.row = *row, .number = asked.number, .every = asked.every};
  if (const auto* number = std::get_if<AskedNumber>(&asked.wanted)) {
    NumberEntry limits = number->limits;
    limits.kinds.clear();
    if (!number->kind.empty()) {
      limits.kinds = kindsNamed(number->kind, vocabulary);
      if (limits.kinds.empty()) return std::unexpected(noKindNamed(number->kind, vocabulary));
      auto here = kindsInRow(limits.kinds, vocabulary, *row);
      if (!here) return std::unexpected(std::move(here.error()));
      limits.kinds = std::move(*here);
    } else if (auto values = valuesInRow(vocabulary, *row); !values) {
      return std::unexpected(std::move(values.error()));
    }
    rule.wanted = std::move(limits);
  } else {
    auto entries = entriesOf(std::get<std::vector<std::string>>(asked.wanted), vocabulary, *row);
    if (!entries) return std::unexpected(std::move(entries.error()));
    rule.wanted = std::move(*entries);
  }
  if (auto checked = ItemMatcher::check(rule, vocabulary); !checked) return std::unexpected(std::move(checked.error()));
  return rule;
}

}
