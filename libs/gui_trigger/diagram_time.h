/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>
#include <string_view>

#include "translator.h"
#include "trigger_json.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

struct TimeField {
  StepPlace place;
  TimeRole role = TimeRole::Within;
  bool operator==(const TimeField&) const = default;
};

std::expected<trigger_file::TriggerFile, std::string> withTypedTime(const trigger_file::TriggerFile& trigger,
                                                                    const TimeField& field, std::string_view text,
                                                                    const i18n::Translator& translator);

}
