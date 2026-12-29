/*
 * SPDX-License-Identifier: MIT
 */

#include "asked_text.h"

#include <algorithm>
#include <format>
#include <numeric>
#include <utility>
#include <variant>

#include "decoded_edit.h"
#include "decoded_sentence.h"
#include "message_text.h"

namespace bitoscope::gui_trigger {

using trigger_sentence::itemWords;
using trigger_sentence::numberLimits;

using namespace trigger_items;

namespace {

constexpr size_t kFewestFolded = 3;

std::vector<ItemChip> chipsOfEntries(const std::vector<ItemEntry>& entries, const Vocabulary& vocabulary,
                                     const i18n::Translator& translator) {
  std::vector<ItemChip> chips;
  for (const ItemEntry& entry : entries) {
    std::string words = itemWords(entry, vocabulary, translator);
    if (entry.count > 1) words += std::format(" x{}", entry.count);
    chips.push_back({std::move(words), entry.kinds.empty() && entry.value.test == Test::Any});
  }
  return chips;
}

std::optional<uint32_t> idOfRow(const Vocabulary& vocabulary, std::string_view name) {
  const auto row = rowNamed(vocabulary, name);
  return row ? std::optional(*row) : std::nullopt;
}

bool canBeIn(const Kind& kind, std::optional<uint32_t> row) { return !row || kind.canBeIn(*row); }

}

ItemsRead readItems(std::string_view text, const Vocabulary& vocabulary, std::string_view row,
                    const i18n::Translator& translator) {
  const auto entries = parseItems(text, vocabulary, idOfRow(vocabulary, row));
  if (!entries) return {{}, entries.error()};
  return {chipsOfEntries(*entries, vocabulary, translator), std::nullopt};
}

std::vector<ItemChip> chipsOf(const AskedItems& asked, const Vocabulary* vocabulary,
                              const i18n::Translator& translator) {
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  constexpr bool any = false;
  const std::string typed = itemsLine(asked);
  const auto rule = vocabulary != nullptr ? std::optional(ruleOf(asked, *vocabulary)) : std::nullopt;
  const bool wrong = rule && !*rule;
  if (const auto* number = std::get_if<AskedNumber>(&asked.wanted)) {
    return {{trf("number {0}", numberLimits(number->limits, translator)), any, wrong}};
  }
  if (rule && *rule) return chipsOfEntries(std::get<std::vector<ItemEntry>>((*rule)->wanted), *vocabulary, translator);
  return {{typed.empty() ? std::string("...") : trigger_file::shownText(typed), any, wrong}};
}

std::string askedProblem(const AskedItems& asked, const Vocabulary& vocabulary) {
  const auto* texts = std::get_if<std::vector<std::string>>(&asked.wanted);
  if (texts != nullptr && texts->size() == 1) {
    if (const auto entries = parseItems(texts->front(), vocabulary, idOfRow(vocabulary, asked.row)); !entries) return entries.error().message;
  }
  const auto rule = ruleOf(asked, vocabulary);
  return rule ? std::string() : rule.error();
}

std::vector<std::string> rowsOf(const Vocabulary& vocabulary) {
  std::vector<std::string> rows;
  for (const decode::AnnotationRow& row : vocabulary.rows) {
    if (!whyNoTrigger(vocabulary, row)) rows.push_back(row.name);
  }
  return rows;
}

std::vector<std::string> kindsWithValue(const Vocabulary& vocabulary, std::string_view row) {
  const std::optional<uint32_t> id = idOfRow(vocabulary, row);
  std::vector<std::string> kinds;
  for (const Kind& kind : vocabulary.kinds) {
    if (kind.name.empty() || !kind.hasValue || kind.bits == 0 || kind.framing || !canBeIn(kind, id)) continue;
    if (!std::ranges::contains(kinds, kind.name)) kinds.push_back(kind.name);
  }
  return kinds;
}

std::string itemsHelp(const Vocabulary& vocabulary, std::string_view row, const i18n::Translator& translator) {
  const std::optional<uint32_t> id = idOfRow(vocabulary, row);
  const auto tr = [&](const char* text) { return translator.tr(text); };
  const auto trf = [&](const char* format, const auto&... args) { return translator.format(format, args...); };
  std::string help = tr("9F: this value, 4?: one digit open, ??: any item, ?? x7: seven of them\n"
                        "not 00, below 10, above 80, 10 to 1F, \"OK\" as text");
  std::vector<std::string> names;
  for (const Kind& kind : vocabulary.kinds) {
    if (kind.name.empty() || !canBeIn(kind, id)) continue;
    if (!std::ranges::contains(names, kind.name)) names.push_back(kind.name);
  }
  if (names.empty()) return help;
  std::string listed;
  for (const std::string& name : names) listed += std::format("{}{}", listed.empty() ? "" : ", ", name);
  return std::format("{}\n{}", help, trf("Names: {0}", listed));
}

std::vector<ItemChip> foldedChips(std::vector<ItemChip> chips, float room,
                                  const std::function<float(const ItemChip&)>& widthOf) {
  const auto widthOfAll = [&](const std::vector<ItemChip>& all) {
    return std::accumulate(all.begin(), all.end(), 0.0f,
                           [&](float sum, const ItemChip& chip) { return sum + widthOf(chip); });
  };
  if (chips.size() < kFewestFolded || widthOfAll(chips) <= room) return chips;
  std::vector<ItemChip> folded;
  for (size_t kept = chips.size() - 2; kept > 0; --kept) {
    folded.assign(chips.begin(), chips.begin() + static_cast<std::ptrdiff_t>(kept));
    folded.push_back({std::format("+{}", chips.size() - kept - 1), true});
    folded.push_back(chips.back());
    if (widthOfAll(folded) <= room) break;
  }
  return folded;
}

}
