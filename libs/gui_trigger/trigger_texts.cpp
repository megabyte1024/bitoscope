/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_texts.h"

#include <algorithm>

#include "trigger_sentence.h"

namespace bitoscope::gui_trigger {

using trigger_sentence::triggerSentence;

void TriggerTexts::follow(const trigger_row::RowSpec& row, const Capturing& capturing, uint64_t wordsVersion,
                          const i18n::Translator& translator) {
  const bool same = source_ && source_->row == row && source_->rateMilliHz == capturing.rateMilliHz &&
                    source_->wordsVersion == wordsVersion && source_->language == translator.language() &&
                    std::ranges::equal(source_->deviceChannels, capturing.deviceChannels);
  if (same) return;
  sentence_ = triggerSentence(row, translator, vocabulariesIn(capturing));
  problems_.clear();
  for (size_t step = 0; step < row.steps.size(); ++step) {
    problems_.push_back(stepProblem(row, step, capturing));
  }
  source_ = Source{row,
                   {capturing.deviceChannels.begin(), capturing.deviceChannels.end()},
                   capturing.rateMilliHz,
                   wordsVersion,
                   std::string(translator.language())};
}

}
