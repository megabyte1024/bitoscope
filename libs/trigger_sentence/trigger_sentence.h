/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "row_spec.h"
#include "translator.h"
#include "vocabulary.h"

namespace bitoscope::trigger_sentence {

std::vector<std::string> triggerSentence(const trigger_row::RowSpec& row, const i18n::Translator& translator,
                                         std::span<const trigger_items::Vocabulary> vocabularies = {});

std::string lineName(const trigger_row::RowSpec& row, trigger_row::LineId line);
std::string busName(const trigger_row::RowSpec& row, const std::vector<trigger_row::LineId>& lines,
                    const i18n::Translator& translator);
std::string countText(trigger_row::CountRule rule, uint32_t lowest, uint32_t highest,
                      const i18n::Translator& translator);

std::string withUnitsKept(std::string_view text);

std::string stepSummary(const trigger_row::RowSpec& row, size_t step, const i18n::Translator& translator,
                        std::span<const trigger_items::Vocabulary> vocabularies = {});

std::string decoderName(const trigger_row::RowSpec& row, trigger_row::DecoderId decoder,
                        std::span<const trigger_items::Vocabulary> vocabularies = {});

}
