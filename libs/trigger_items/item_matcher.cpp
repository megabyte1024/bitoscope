/*
 * SPDX-License-Identifier: MIT
 */

#include "item_matcher.h"

#include <algorithm>
#include <format>
#include <limits>

#include "item_text.h"

namespace bitoscope::trigger_items {

namespace {

constexpr uint32_t kWidestNumber = 64;

uint32_t valueBits(const NumberEntry& number, uint32_t bits) {
  return (std::min)(number.isSigned ? bits - 1 : bits, kWidestNumber - 1);
}

bool contains(const std::vector<uint32_t>& list, uint32_t value) {
  return std::ranges::find(list, value) != list.end();
}

std::optional<std::string> problemWith(const std::vector<ItemEntry>& entries) {
  if (entries.empty()) return "nothing to wait for";
  uint64_t items = 0;
  for (const ItemEntry& entry : entries) {
    if (entry.count == 0) return "count is 1 to 256";
    items += entry.count;
  }
  if (items > kMostItems) return "more than 256 items";
  return std::nullopt;
}

std::optional<std::string> problemWithLimits(const NumberEntry& number, uint32_t bits) {
  const std::string made = std::format("{}number of {} {}", number.isSigned ? "signed " : "", number.items,
                                       number.items == 1 ? "item" : "items");
  const int64_t highest = std::numeric_limits<int64_t>::max() >> (kWidestNumber - 1 - valueBits(number, bits));
  const int64_t lowest = number.isSigned ? -highest - 1 : 0;
  const auto outside = [&](int64_t limit) { return limit < lowest || limit > highest; };
  const bool range = number.test == NumberTest::Range;
  if (outside(number.low) || (range && outside(number.high))) {
    return std::format("{} does not fit {}: {} to {}", numberText(outside(number.low) ? number.low : number.high), made,
                       numberText(lowest), numberText(highest));
  }
  if (number.test == NumberTest::Below && number.low == lowest) {
    return std::format("no {} is below {}", made, numberText(lowest));
  }
  const bool holdsHigher = !number.isSigned && bits == kWidestNumber;
  if (number.test == NumberTest::Above && number.low == highest && !holdsHigher) {
    return std::format("no {} is above {}", made, numberText(highest));
  }
  if (range && number.inverted && number.low == lowest && number.high == highest && !holdsHigher) {
    return std::format("every {} lies in {} to {}", made, numberText(lowest), numberText(highest));
  }
  return std::nullopt;
}

std::optional<std::string> problemWith(const NumberEntry& number, const Vocabulary& vocabulary) {
  if (auto problem = numberProblem(number)) return problem;
  uint32_t narrowest = 0;
  uint32_t widest = 0;
  for (const Kind& kind : vocabulary.kinds) {
    if (!kind.hasValue || kind.bits == 0 || kind.framing) continue;
    if (!number.kinds.empty() && !contains(number.kinds, kind.id)) continue;
    narrowest = narrowest == 0 ? kind.bits : (std::min)(narrowest, kind.bits);
    widest = (std::max)(widest, kind.bits);
  }
  if (narrowest == 0) return "items of this row have no number";
  if (uint64_t{narrowest} * number.items > kWidestNumber)
    return std::format("number of {} items of {} bits is wider than 64 bits", number.items, narrowest);
  const uint64_t bits = (std::min)(uint64_t{widest} * number.items, uint64_t{kWidestNumber});
  return problemWithLimits(number, static_cast<uint32_t>(bits));
}

std::optional<std::string> problemWith(const ItemStepRule& rule, const Vocabulary& vocabulary) {
  if (auto problem = startProblem(rule.number, rule.every)) return problem;
  if (const auto* number = std::get_if<NumberEntry>(&rule.wanted)) return problemWith(*number, vocabulary);
  return problemWith(std::get<std::vector<ItemEntry>>(rule.wanted));
}

}

std::optional<std::string> startProblem(uint64_t number, uint64_t every) {
  if (every != 0 && number == 0) return "'every' needs item number to count from";
  if (number > kMostItemNumber) return "item number is at most 1'000'000";
  if (every > kMostEvery) return "'every' is at most 1'024";
  return std::nullopt;
}

std::optional<std::string> numberProblem(const NumberEntry& number) {
  if (number.items == 0 || number.items > kMostNumberItems) return "number is made of 1 to 4 items";
  if (number.test == NumberTest::Range && number.low > number.high) return "range of number starts above its end";
  if (!number.isSigned && number.low < 0) return "unsigned number has no negative limit";
  return std::nullopt;
}

std::expected<void, std::string> ItemMatcher::check(const ItemStepRule& rule, const Vocabulary& vocabulary) {
  if (const auto problem = problemWith(rule, vocabulary)) return std::unexpected(*problem);
  return {};
}

std::expected<ItemMatcher, std::string> ItemMatcher::create(ItemStepRule rule, const Vocabulary& vocabulary) {
  if (const auto checked = check(rule, vocabulary); !checked) return std::unexpected(checked.error());
  return ItemMatcher(std::move(rule), vocabulary);
}

ItemMatcher::ItemMatcher(ItemStepRule rule, const Vocabulary& vocabulary)
    : rule_(std::move(rule)), vocabulary_(vocabulary) {
  if (const auto* number = std::get_if<NumberEntry>(&rule_.wanted)) {
    named_ = number->kinds;
    length_ = number->items;
  } else {
    const auto& entries = std::get<std::vector<ItemEntry>>(rule_.wanted);
    for (size_t i = 0; i < entries.size(); ++i) {
      named_.insert(named_.end(), entries[i].kinds.begin(), entries[i].kinds.end());
      entryAt_.insert(entryAt_.end(), entries[i].count, i);
    }
    length_ = entryAt_.size();
  }
  seen_.resize(length_);
}

bool ItemMatcher::counts(const DecodedItem& item) const {
  if (item.row != rule_.row) return false;
  const Kind* kind = vocabulary_.kind(item.kind);
  return kind == nullptr || !kind->framing || contains(named_, item.kind);
}

bool ItemMatcher::fits(const ItemEntry& entry, const Seen& item) const {
  if (!entry.kinds.empty() && !contains(entry.kinds, item.kind)) return false;
  const Condition& wanted = entry.value;
  if (wanted.test == Test::Any) return true;
  const Kind* kind = vocabulary_.kind(item.kind);
  if (kind == nullptr || !kind->hasValue) return false;
  if (kind->bits != 0 && wanted.digits != kind->digits()) return false;
  bool holds = false;
  switch (wanted.test) {
    case Test::Any:
    case Test::Is:
      holds = (item.value & ~wanted.unknown) == wanted.low;
      break;
    case Test::Below:
      holds = item.value < wanted.low;
      break;
    case Test::Above:
      holds = item.value > wanted.low;
      break;
    case Test::Range:
      holds = item.value >= wanted.low && item.value <= wanted.high;
      break;
  }
  return holds != wanted.inverted;
}

bool ItemMatcher::numberFits(const NumberEntry& number) const {
  uint64_t value = 0;
  uint32_t width = 0;
  for (size_t i = 0; i < length_; ++i) {
    const Seen& item = back(number.highFirst ? length_ - 1 - i : i);
    const Kind* kind = vocabulary_.kind(item.kind);
    if (kind == nullptr || !kind->hasValue || kind->bits == 0 || kind->bits > kWidestNumber) return false;
    if (!number.kinds.empty() && !contains(number.kinds, item.kind)) return false;
    width += kind->bits;
    if (width > kWidestNumber) return false;
    value = kind->bits == kWidestNumber ? item.value : (value << kind->bits) | item.value;
  }
  if (number.isSigned && width < kWidestNumber && ((value >> (width - 1)) & 1) != 0) value |= ~uint64_t{0} << width;
  const auto compared = [&](int64_t limit) {
    if (number.isSigned) return static_cast<int64_t>(value) <=> limit;
    return value <=> static_cast<uint64_t>(limit);
  };
  switch (number.test) {
    case NumberTest::Below:
      return compared(number.low) < 0;
    case NumberTest::Above:
      return compared(number.low) > 0;
    case NumberTest::Range:
      return (compared(number.low) >= 0 && compared(number.high) <= 0) != number.inverted;
  }
  return false;
}

bool ItemMatcher::matchesEnding() const {
  if (const auto* number = std::get_if<NumberEntry>(&rule_.wanted)) return numberFits(*number);
  const auto& entries = std::get<std::vector<ItemEntry>>(rule_.wanted);
  for (size_t i = 0; i < length_; ++i) {
    if (!fits(entries[entryAt_[i]], back(length_ - 1 - i))) return false;
  }
  return true;
}

std::optional<Completion> ItemMatcher::completionAt(uint64_t end) const {
  if (counted_ < itemsFromStart() || !matchesEnding()) return std::nullopt;
  return Completion{.end = end, .firstItem = counted_ - itemsFromStart()};
}

void ItemMatcher::add(std::span<const DecodedItem> items, std::vector<Taken>& out) {
  for (const DecodedItem& item : items) {
    if (!counts(item)) continue;
    seen_[next_] = {item.kind, item.value};
    next_ = (next_ + 1) % seen_.size();
    ++counted_;
    out.push_back({.begin = item.begin, .completion = completionAt(item.end)});
  }
}

}
