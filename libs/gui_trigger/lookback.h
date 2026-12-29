/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "row_spec.h"
#include "translator.h"

namespace bitoscope::gui_trigger {

struct KeepNote {
  std::string text;
  std::optional<uint32_t> percent;
  std::string button;
};

std::optional<KeepNote> keepNote(const trigger_row::RowSpec& row, uint64_t lengthSamples, uint64_t samplesBefore,
                                 uint64_t rateMilliHz, const i18n::Translator& translator);

}
