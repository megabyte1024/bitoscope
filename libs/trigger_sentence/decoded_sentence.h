/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "asked_items.h"
#include "item_rule.h"
#include "translator.h"
#include "vocabulary.h"

namespace bitoscope::trigger_sentence {

std::string decodedWords(std::string_view decoder, const trigger_items::ItemStepRule& rule,
                         const trigger_items::Vocabulary& vocabulary, const i18n::Translator& translator);

std::string decodedWords(std::string_view decoder, const trigger_items::AskedItems& asked,
                         const i18n::Translator& translator);

std::string itemWords(const trigger_items::ItemEntry& entry, const trigger_items::Vocabulary& vocabulary,
                      const i18n::Translator& translator);
std::string numberLimits(const trigger_items::NumberEntry& number, const i18n::Translator& translator);
std::string beginningWords(const trigger_items::AskedItems& asked, const i18n::Translator& translator);

std::string askedText(const std::vector<std::string>& items, std::string_view between = ", ");

}
