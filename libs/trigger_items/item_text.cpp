/*
 * SPDX-License-Identifier: MIT
 */

#include "item_text.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <format>
#include <optional>

#include "numbers_as_text.h"

namespace bitoscope::trigger_items {

namespace {

constexpr size_t kMostDigits = 16;
constexpr uint32_t kByteDigits = 2;
constexpr uint32_t kWidestValue = 64;

struct Token {
  std::string_view text;
  size_t at = 0;
  bool commaBefore = false;
  bool quoted = false;
  bool closed = true;

  size_t end() const { return at + text.size(); }
};

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::vector<Token> tokensOf(std::string_view text) {
  std::vector<Token> tokens;
  bool comma = false;
  size_t at = 0;
  while (at < text.size()) {
    const char c = text[at];
    if (isSpace(c) || c == ',') {
      comma = comma || c == ',';
      ++at;
      continue;
    }
    size_t end = at + 1;
    Token token{.text = {}, .at = at, .commaBefore = comma};
    if (c == '"') {
      end = text.find('"', at + 1);
      token.quoted = true;
      token.closed = end != std::string_view::npos;
      end = token.closed ? end + 1 : text.size();
    } else if (c != '<' && c != '>') {
      constexpr std::string_view kEnds = " \t\n\r,\"<>";
      end = (std::min)(text.find_first_of(kEnds, at), text.size());
    }
    token.text = text.substr(at, end - at);
    tokens.push_back(token);
    comma = false;
    at = end;
  }
  return tokens;
}

std::optional<uint32_t> nibbleOf(char c) {
  if (c >= '0' && c <= '9') return static_cast<uint32_t>(c - '0');
  if (c >= 'a' && c <= 'f') return static_cast<uint32_t>(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return static_cast<uint32_t>(c - 'A' + 10);
  return std::nullopt;
}

bool isValueLike(const Token& token) {
  return !token.quoted && std::ranges::all_of(token.text, [](char c) { return c == '?' || nibbleOf(c); });
}

bool isWord(const Token& token, std::string_view word) { return !token.quoted && sameName(token.text, word); }

bool startsCondition(const Token& token) {
  return isValueLike(token) || isWord(token, "not") || isWord(token, "below") || isWord(token, "above") ||
         token.text == "<" || token.text == ">";
}

bool isCount(const Token& token) {
  const std::string_view text = token.text;
  return text.size() > 1 && (text[0] == 'x' || text[0] == 'X') && text[1] >= '0' && text[1] <= '9' &&
         std::ranges::all_of(text.substr(1), [](char c) { return (c >= '0' && c <= '9') || c == '\''; });
}

std::optional<uint32_t> countOf(std::string_view digits) {
  uint32_t count = 0;
  const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), count);
  if (read.ec != std::errc{} || read.ptr != digits.data() + digits.size()) return std::nullopt;
  if (count == 0 || count > kMostItems) return std::nullopt;
  return count;
}

std::string_view rowName(const Vocabulary& vocabulary, uint32_t row) {
  const auto found = std::ranges::find(vocabulary.rows, row, &decode::AnnotationRow::id);
  return found == vocabulary.rows.end() ? std::string_view() : std::string_view(found->name);
}

class Parser {
 public:
  Parser(std::string_view text, const Vocabulary& vocabulary, std::optional<uint32_t> row)
      : tokens_(tokensOf(text)), vocabulary_(vocabulary), row_(row) {}

  std::expected<std::vector<ItemEntry>, Mistake> parse() {
    if (tokens_.empty()) return std::unexpected(Mistake{0, 0, "nothing to wait for"});
    while (next_ < tokens_.size()) {
      if (auto done = entry(); !done) return std::unexpected(done.error());
    }
    return std::move(entries_);
  }

 private:
  using Done = std::expected<void, Mistake>;

  static std::unexpected<Mistake> wrong(const Token& token, std::string message) {
    return std::unexpected(Mistake{token.at, token.text.size(), std::move(message)});
  }

  static std::unexpected<Mistake> wrong(const Token& first, const Token& last, std::string message) {
    return std::unexpected(Mistake{first.at, last.end() - first.at, std::move(message)});
  }

  const Token* following() const {
    return next_ < tokens_.size() && !tokens_[next_].commaBefore ? &tokens_[next_] : nullptr;
  }

  std::vector<uint32_t> kindsNamedHere() {
    size_t longest = 0;
    std::string_view found;
    for (const Kind& kind : vocabulary_.kinds) {
      const std::vector<Token> words = tokensOf(kind.name);
      if (words.size() <= longest || next_ + words.size() > tokens_.size()) continue;
      bool all = true;
      for (size_t i = 0; i < words.size(); ++i) {
        const Token& token = tokens_[next_ + i];
        all = all && !token.quoted && sameName(token.text, words[i].text) && (i == 0 || !token.commaBefore);
      }
      if (!all) continue;
      longest = words.size();
      found = kind.name;
    }
    if (longest == 0) return {};
    next_ += longest;
    return kindsNamed(found, vocabulary_);
  }

  bool meant(const Kind& kind, const std::vector<uint32_t>& kinds) const {
    if (!kinds.empty()) return std::ranges::find(kinds, kind.id) != kinds.end();
    return !kind.framing && (!row_ || kind.canBeIn(*row_));
  }

  bool anyHasValue(const std::vector<uint32_t>& kinds) const {
    return std::ranges::any_of(kinds, [&](uint32_t id) { return vocabulary_.kind(id)->hasValue; });
  }

  std::vector<uint32_t> widthsOf(const std::vector<uint32_t>& kinds) const {
    std::vector<uint32_t> widths;
    for (const Kind& kind : vocabulary_.kinds) {
      if (!meant(kind, kinds) || !kind.hasValue || kind.bits == 0) continue;
      if (std::ranges::find(widths, kind.digits()) == widths.end()) widths.push_back(kind.digits());
    }
    std::ranges::sort(widths);
    return widths;
  }

  std::optional<uint64_t> highestOf(const std::vector<uint32_t>& kinds, size_t digits) const {
    std::optional<uint64_t> highest;
    for (const Kind& kind : vocabulary_.kinds) {
      if (!meant(kind, kinds) || !kind.hasValue || kind.bits == 0 || kind.digits() != digits) continue;
      const uint32_t bits = (std::min)(kind.bits, kWidestValue);
      highest = (std::max)(highest.value_or(0), UINT64_MAX >> (kWidestValue - bits));
    }
    return highest;
  }

  static std::string listed(const std::vector<uint32_t>& widths) {
    std::string text;
    for (const uint32_t width : widths) text += std::format("{}{}", text.empty() ? "" : " or ", width);
    return text;
  }

  static std::string digitCount(size_t count) { return std::format("{} digit{}", count, count == 1 ? "" : "s"); }

  std::string otherWidth(std::string_view typed, const std::vector<uint32_t>& kinds,
                         const std::vector<uint32_t>& widths) const {
    const std::string needed = widths.size() == 1 && widths.front() == 1 ? "1 digit"
                                                                        : std::format("{} digits", listed(widths));
    std::string text = std::format("'{}' has {}; type {}", typed, digitCount(typed.size()), needed);
    const size_t width = widths.front();
    std::string example(typed.substr((std::min)(typed.find_first_not_of('0'), typed.size() - 1)));
    if (example.size() > width) return text;
    example.insert(0, width - example.size(), '0');
    uint64_t value = 0;
    for (const char c : example) value = (value << 4) | nibbleOf(c).value_or(0);
    const auto highest = highestOf(kinds, width);
    if (highest && value > *highest) return text;
    return std::format("{}, such as {}", text, example);
  }

  std::expected<uint64_t, Mistake> number(const Token& token, const std::vector<uint32_t>& kinds, uint64_t* unknown) {
    if (token.text.size() > kMostDigits) return wrong(token, "value has at most 16 digits");
    const std::vector<uint32_t> widths = widthsOf(kinds);
    if (!widths.empty() && std::ranges::find(widths, token.text.size()) == widths.end()) {
      return wrong(token, otherWidth(token.text, kinds, widths));
    }
    uint64_t value = 0;
    uint64_t mask = 0;
    for (const char c : token.text) {
      value = (value << 4) | nibbleOf(c).value_or(0);
      mask = (mask << 4) | (c == '?' ? 0xFu : 0u);
    }
    if (const auto highest = highestOf(kinds, token.text.size()); highest && value > *highest) {
      return wrong(token, std::format("'{}' does not fit value of {} bits; highest is {}", token.text,
                                      std::bit_width(*highest),
                                      valueText(*highest, 0, static_cast<uint32_t>(token.text.size()))));
    }
    if (unknown != nullptr) {
      *unknown = mask;
    } else if (mask != 0) {
      return wrong(token, std::format("'{}' has unknown digit, which range and limit cannot have", token.text));
    }
    return value;
  }

  std::expected<Condition, Mistake> condition(const std::vector<uint32_t>& kinds) {
    Condition condition;
    const Token first = tokens_[next_++];
    Token token = first;
    const auto after = [&](const Token& word) -> std::expected<Token, Mistake> {
      const Token* value = following();
      if (value == nullptr || !startsCondition(*value))
        return wrong(word, std::format("value is missing after '{}'", word.text));
      ++next_;
      return *value;
    };
    if (isWord(token, "not")) {
      condition.inverted = true;
      const auto value = after(token);
      if (!value) return std::unexpected(value.error());
      token = *value;
    }
    const bool below = isWord(token, "below") || token.text == "<";
    if (below || isWord(token, "above") || token.text == ">") {
      if (condition.inverted) return wrong(first, token, "'not' does not go with 'below' or 'above'");
      condition.test = below ? Test::Below : Test::Above;
      const auto value = after(token);
      if (!value) return std::unexpected(value.error());
      if (!isValueLike(*value)) return wrong(token, std::format("value is missing after '{}'", token.text));
      const auto limit = number(*value, kinds, nullptr);
      if (!limit) return std::unexpected(limit.error());
      condition.digits = static_cast<uint32_t>(value->text.size());
      condition.low = *limit;
      if (*limit == (below ? 0 : highestOf(kinds, value->text.size()))) {
        return wrong(first, *value, std::format("no value is {} {}", below ? "below" : "above",
                                                valueText(*limit, 0, condition.digits)));
      }
      return condition;
    }
    if (!isValueLike(token)) return wrong(first, std::format("value is missing after '{}'", first.text));
    if (token.text.find_first_not_of('?') == std::string_view::npos) {
      if (condition.inverted) return wrong(first, std::format("value is missing after '{}'", first.text));
      return condition;
    }
    const Token* to = following();
    const bool range = to != nullptr && isWord(*to, "to");
    uint64_t unknown = 0;
    const auto low = number(token, kinds, range ? nullptr : &unknown);
    if (!low) return std::unexpected(low.error());
    condition.test = range ? Test::Range : Test::Is;
    condition.digits = static_cast<uint32_t>(token.text.size());
    condition.low = *low;
    condition.unknown = unknown;
    if (!range) return condition;
    const Token word = *to;
    ++next_;
    const auto end = after(word);
    if (!end) return std::unexpected(end.error());
    if (!isValueLike(*end)) return wrong(word, "value is missing after 'to'");
    const auto high = number(*end, kinds, nullptr);
    if (!high) return std::unexpected(high.error());
    const std::string_view written(token.text.data(), end->text.data() + end->text.size() - token.text.data());
    if (end->text.size() != token.text.size())
      return wrong(token, *end, std::format("ends of range differ in digits: '{}'", written));
    if (*high < *low) return wrong(token, *end, std::format("range starts above its end: '{}'", written));
    if (condition.inverted && *low == 0 && *high == highestOf(kinds, end->text.size()))
      return wrong(first, *end, std::format("every value lies in '{}'", written));
    condition.high = *high;
    return condition;
  }

  Done add(ItemEntry entry, const Token& place) {
    items_ += entry.count;
    if (items_ > kMostItems) return wrong(place, "more than 256 items");
    entries_.push_back(std::move(entry));
    return {};
  }

  Done bytes(const std::vector<uint32_t>& kinds) {
    const Token token = tokens_[next_++];
    if (!token.closed) return wrong(token, "quote is not closed");
    const std::string_view text = token.text.substr(1, token.text.size() - 2);
    if (text.empty()) return wrong(token, "quotes hold no text");
    const std::vector<uint32_t> widths = widthsOf(kinds);
    if (!widths.empty() && std::ranges::find(widths, kByteDigits) == widths.end())
      return wrong(token, std::format("bytes of text have 2 digits; values have {}", listed(widths)));
    for (const char c : text) {
      const Condition is{.test = Test::Is, .digits = kByteDigits, .low = static_cast<uint8_t>(c)};
      if (auto done = add({.kinds = kinds, .value = is}, token); !done) return done;
    }
    return {};
  }

  Done anyOfRow(const Token& token) const {
    const bool some = std::ranges::any_of(vocabulary_.kinds, [&](const Kind& kind) { return meant(kind, {}); });
    if (some) return {};
    std::string names;
    for (const Kind& kind : vocabulary_.kinds) {
      if (!kind.canBeIn(*row_) || kind.name.empty()) continue;
      names += std::format("{}{}", names.empty() ? "" : ", ", kind.name);
    }
    if (names.empty()) return wrong(token, std::format("row '{}' has no items", rowName(vocabulary_, *row_)));
    return wrong(token, std::format("'?\?' skips every item of row '{}': name one of them: {}",
                                    rowName(vocabulary_, *row_), names));
  }

  Done entry() {
    const size_t start = next_;
    ItemEntry entry{.kinds = kindsNamedHere()};
    const bool named = !entry.kinds.empty();
    if (named && row_) {
      auto here = kindsInRow(entry.kinds, vocabulary_, *row_);
      if (!here) return wrong(tokens_[start], tokens_[next_ - 1], std::move(here.error()));
      entry.kinds = std::move(*here);
    }
    const bool takesValue = !named || anyHasValue(entry.kinds);
    const Token* token = named ? following() : &tokens_[start];
    if (takesValue && token != nullptr && token->quoted) {
      if (!named && row_) {
        if (auto values = valuesInRow(vocabulary_, *row_); !values) return wrong(*token, std::move(values.error()));
      }
      return bytes(entry.kinds);
    }
    if (takesValue && token != nullptr && startsCondition(*token)) {
      auto found = condition(entry.kinds);
      if (!found) return std::unexpected(found.error());
      entry.value = *found;
      if (!named && row_) {
        if (entry.value.test == Test::Any) {
          if (auto any = anyOfRow(*token); !any) return any;
        } else if (auto values = valuesInRow(vocabulary_, *row_); !values) {
          return wrong(*token, std::move(values.error()));
        }
      }
    } else if (!named) {
      if (isCount(*token)) return wrong(*token, std::format("no value stands before '{}'", token->text));
      return wrong(*token, noKindNamed(token->text, vocabulary_));
    }
    Token place = tokens_[next_ - 1];
    if (const Token* count = following(); count != nullptr && isCount(*count)) {
      ++next_;
      const Token* rest = next_ < tokens_.size() ? &tokens_[next_] : nullptr;
      if (rest != nullptr && rest->commaBefore && rest->at == count->end() + 1 && rest->text.size() == 3 &&
          std::ranges::all_of(rest->text, [](char c) { return c >= '0' && c <= '9'; })) {
        const std::string_view written(count->text.data(), rest->end() - count->at);
        return wrong(*count, *rest, std::format("number has no comma: '{}'", written));
      }
      const auto number = countOf(count->text.substr(1));
      if (!number) return wrong(*count, std::format("count is 1 to 256: '{}'", count->text));
      entry.count = *number;
      place = *count;
    }
    return add(std::move(entry), place);
  }

  std::vector<Token> tokens_;
  const Vocabulary& vocabulary_;
  std::optional<uint32_t> row_;
  std::vector<ItemEntry> entries_;
  size_t next_ = 0;
  uint32_t items_ = 0;
};

std::string conditionText(const Condition& condition) {
  const std::string_view negation = condition.inverted ? "not " : "";
  const std::string low = valueText(condition.low, condition.unknown, condition.digits);
  switch (condition.test) {
    case Test::Any:
      return "??";
    case Test::Is:
      return std::format("{}{}", negation, low);
    case Test::Below:
      return std::format("below {}", low);
    case Test::Above:
      return std::format("above {}", low);
    case Test::Range:
      return std::format("{}{} to {}", negation, low, valueText(condition.high, 0, condition.digits));
  }
  return {};
}

}

std::expected<std::vector<ItemEntry>, Mistake> parseItems(std::string_view text, const Vocabulary& vocabulary,
                                                          std::optional<uint32_t> row) {
  return Parser(text, vocabulary, row).parse();
}

std::string writeItems(const std::vector<ItemEntry>& entries, const Vocabulary& vocabulary) {
  std::string text;
  for (const ItemEntry& entry : entries) {
    if (!text.empty()) text += ", ";
    if (entry.kinds.empty()) {
      text += conditionText(entry.value);
    } else {
      const Kind* kind = vocabulary.kind(entry.kinds.front());
      text += kind == nullptr ? std::string_view() : std::string_view(kind->name);
      if (entry.value.test != Test::Any) text += std::format(" {}", conditionText(entry.value));
    }
    if (entry.count != 1) text += std::format(" x{}", entry.count);
  }
  return text;
}

std::vector<uint32_t> kindsNamed(std::string_view name, const Vocabulary& vocabulary) {
  std::vector<uint32_t> kinds;
  for (const Kind& kind : vocabulary.kinds) {
    if (!kind.name.empty() && sameName(kind.name, name)) kinds.push_back(kind.id);
  }
  return kinds;
}

std::expected<std::vector<uint32_t>, std::string> kindsInRow(const std::vector<uint32_t>& kinds,
                                                             const Vocabulary& vocabulary, uint32_t row) {
  std::vector<uint32_t> here;
  std::vector<uint32_t> elsewhere;
  std::string_view name;
  for (const uint32_t id : kinds) {
    const Kind* kind = vocabulary.kind(id);
    name = kind->name;
    if (kind->canBeIn(row)) {
      here.push_back(id);
    } else {
      elsewhere.insert(elsewhere.end(), kind->rows.begin(), kind->rows.end());
    }
  }
  if (!here.empty() || kinds.empty()) return here;
  std::string names;
  size_t count = 0;
  for (const decode::AnnotationRow& other : vocabulary.rows) {
    if (std::ranges::find(elsewhere, other.id) == elsewhere.end()) continue;
    names += std::format("{}'{}'", count++ == 0 ? "" : ", ", other.name);
  }
  std::string text = std::format("row '{}' has no '{}'", rowName(vocabulary, row), name);
  if (count != 0) text += std::format(": it is in {} {}", count == 1 ? "row" : "rows", names);
  return std::unexpected(std::move(text));
}

std::expected<void, std::string> valuesInRow(const Vocabulary& vocabulary, uint32_t row) {
  const bool some = std::ranges::any_of(vocabulary.kinds, [row](const Kind& kind) {
    return kind.hasValue && !kind.framing && kind.canBeIn(row);
  });
  if (some) return {};
  return std::unexpected(std::format("row '{}' has no values", rowName(vocabulary, row)));
}

std::string noKindNamed(std::string_view name, const Vocabulary& vocabulary) {
  std::string names;
  std::vector<std::string_view> seen;
  for (const Kind& kind : vocabulary.kinds) {
    if (kind.name.empty() || std::ranges::find(seen, std::string_view(kind.name)) != seen.end()) continue;
    seen.push_back(kind.name);
    names += std::format("{}{}", names.empty() ? "" : ", ", kind.name);
  }
  if (names.empty()) return std::format("no kind is named '{}'; decoder names no kinds", name);
  return std::format("no kind is named '{}'; kinds: {}", name, names);
}

std::string numberText(int64_t number) {
  const uint64_t magnitude = number < 0 ? 0 - static_cast<uint64_t>(number) : static_cast<uint64_t>(number);
  return std::format("{}{}", number < 0 ? "-" : "", display_text::withThousands(magnitude));
}

std::string valueText(uint64_t value, uint64_t unknown, uint32_t digits) {
  std::string text = std::format("{:0{}X}", value, digits);
  for (size_t i = 0; i < text.size(); ++i) {
    if (((unknown >> (4 * (text.size() - 1 - i))) & 0xF) != 0) text[i] = '?';
  }
  return text;
}

}
