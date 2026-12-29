/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "reached_text.h"
#include "row_spec.h"
#include "translator.h"

namespace bitoscope::gui_trigger {

class ArmedCounts {
 public:
  void start(const trigger_row::RowSpec& row);
  void counted(const trigger_row::StepCounts& counts);
  void keepFor(const trigger_row::RowSpec& row);
  std::vector<std::string> cardTexts(const i18n::Translator& translator) const;
  std::optional<size_t> waitsAt() const;
  std::string statusLine(const i18n::Translator& translator) const;

 private:
  bool shown() const;

  std::optional<trigger_row::RowSpec> row_;
  trigger_row::StepCounts counts_;
};

}
