/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "asked_items.h"
#include "item_text.h"
#include "translator.h"

namespace bitoscope::gui_trigger {

struct ItemChip {
  std::string text;
  bool any = false;
  bool wrong = false;
  bool operator==(const ItemChip&) const = default;
};

struct ItemsRead {
  std::vector<ItemChip> chips;
  std::optional<trigger_items::Mistake> mistake;
};

ItemsRead readItems(std::string_view text, const trigger_items::Vocabulary& vocabulary, std::string_view row,
                    const i18n::Translator& translator);

std::vector<ItemChip> chipsOf(const trigger_items::AskedItems& asked, const trigger_items::Vocabulary* vocabulary,
                              const i18n::Translator& translator);

std::string askedProblem(const trigger_items::AskedItems& asked, const trigger_items::Vocabulary& vocabulary);

std::vector<std::string> rowsOf(const trigger_items::Vocabulary& vocabulary);
std::vector<std::string> kindsWithValue(const trigger_items::Vocabulary& vocabulary, std::string_view row);
std::string itemsHelp(const trigger_items::Vocabulary& vocabulary, std::string_view row,
                      const i18n::Translator& translator);

std::vector<ItemChip> foldedChips(std::vector<ItemChip> chips, float room,
                                  const std::function<float(const ItemChip&)>& widthOf);

}
