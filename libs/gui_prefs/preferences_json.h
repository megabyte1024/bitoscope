/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "preferences.h"

namespace bitoscope::gui_prefs {

std::expected<Preferences, std::string> parsePreferences(std::string_view json,
                                                         std::vector<std::string>* warnings = nullptr);

std::string serializePreferences(const Preferences& preferences);

std::expected<std::string, std::string> withChanges(std::string_view stored, const Preferences& before,
                                                    const Preferences& now);

}
