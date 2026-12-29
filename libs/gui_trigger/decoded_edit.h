/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "asked_items.h"
#include "trigger_json.h"
#include "trigger_places.h"

namespace bitoscope::gui_trigger {

enum class Beginning { AnyItem, FirstItem, ItemNumber, EveryItems };

struct NumberChoice {
  ValueRule rule = ValueRule::Above;
  int64_t first = 0;
  int64_t second = 0;
  bool operator==(const NumberChoice&) const = default;
};

std::string itemsLine(const trigger_items::AskedItems& asked);
Beginning beginningOf(const trigger_items::AskedItems& asked);

bool setDecodedRow(trigger_file::TriggerFile& trigger, const StepPlace& place, std::string_view row);
bool setAskedItems(trigger_file::TriggerFile& trigger, const StepPlace& place, std::string_view text);
bool setBeginning(trigger_file::TriggerFile& trigger, const StepPlace& place, Beginning beginning);
bool setItemNumber(trigger_file::TriggerFile& trigger, const StepPlace& place, uint64_t number);
bool setEvery(trigger_file::TriggerFile& trigger, const StepPlace& place, uint64_t every);
bool askForNumber(trigger_file::TriggerFile& trigger, const StepPlace& place);
bool askForItems(trigger_file::TriggerFile& trigger, const StepPlace& place);
bool setAskedNumber(trigger_file::TriggerFile& trigger, const StepPlace& place,
                    const trigger_items::AskedNumber& number);

NumberChoice numberChoice(const trigger_items::NumberEntry& limits);
trigger_items::NumberEntry withChoice(trigger_items::NumberEntry limits, const NumberChoice& choice);
trigger_items::NumberEntry withRule(trigger_items::NumberEntry limits, ValueRule rule);
std::expected<int64_t, std::string> parseNumber(std::string_view text);

}
