/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace bitoscope::gui_test_input {

struct PreferencesChoice {
  std::filesystem::path file;
  std::string note;
};

PreferencesChoice choosePreferencesFile(bool hookActive, std::optional<std::string_view> overrideValue,
                                        const std::filesystem::path& defaultFile);

}
