/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "row_spec.h"
#include "session_decoders.h"
#include "translator.h"

namespace bitoscope::gui_trigger {

using StepNumbers = std::vector<size_t>;

struct TriggerUse {
  std::map<uint32_t, StepNumbers> stepsOfChannel;
  std::map<std::string, StepNumbers> stepsOfDecoder;
  bool operator==(const TriggerUse&) const = default;
};

TriggerUse triggerUse(const trigger_row::RowSpec& row, std::span<const SessionDecoder> session);

std::string stepsText(const StepNumbers& steps, const i18n::Translator& translator);

std::string nameOrSentence(const std::string& name, std::span<const std::string> sentence);

}
