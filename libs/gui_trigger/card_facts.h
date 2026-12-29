/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "row_words.h"
#include "translator.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

struct Capturing {
  std::span<const uint32_t> deviceChannels;
  uint64_t rateMilliHz = 0;
  const RowWords* words = nullptr;
};

struct TriggerProblem {
  std::optional<size_t> step;
  std::string text;
  std::optional<uint32_t> channelToAdd;
  bool atItems = false;
};

struct CardFacts {
  std::string title;
  std::string summary;
  std::optional<TriggerProblem> problem;
};

std::span<const trigger_items::Vocabulary> vocabulariesIn(const Capturing& capturing);

const char* kindTitle(StepKind kind, const i18n::Translator& translator);
const char* kindPurpose(StepKind kind, const i18n::Translator& translator);

std::optional<TriggerProblem> stepProblem(const trigger_row::RowSpec& row, size_t step, const Capturing& capturing);
std::optional<TriggerProblem> triggerProblem(const trigger_row::RowSpec& row, const Capturing& capturing);

CardFacts cardFacts(const trigger_row::RowSpec& row, size_t step, const Capturing& capturing,
                    const i18n::Translator& translator);

std::string timeInSamples(const trigger_row::RowSpec& row, const StepPlace& place, TimeRole role,
                          uint64_t rateMilliHz, const i18n::Translator& translator);

}
