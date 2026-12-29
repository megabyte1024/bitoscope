/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "card_facts.h"
#include "row_spec.h"
#include "translator.h"

namespace bitoscope::gui_trigger {

class TriggerTexts {
 public:
  void follow(const trigger_row::RowSpec& row, const Capturing& capturing, uint64_t wordsVersion,
              const i18n::Translator& translator);

  const std::vector<std::string>& sentence() const { return sentence_; }
  const std::vector<std::optional<TriggerProblem>>& problems() const { return problems_; }

 private:
  struct Source {
    trigger_row::RowSpec row;
    std::vector<uint32_t> deviceChannels;
    uint64_t rateMilliHz = 0;
    uint64_t wordsVersion = 0;
    std::string language;
  };

  std::optional<Source> source_;
  std::vector<std::string> sentence_;
  std::vector<std::optional<TriggerProblem>> problems_;
};

}
