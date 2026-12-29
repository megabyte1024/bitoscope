/*
 * SPDX-License-Identifier: MIT
 */

#include "preferences_choice.h"

#include <format>

#include "path_text.h"

namespace bitoscope::gui_test_input {

PreferencesChoice choosePreferencesFile(bool hookActive, std::optional<std::string_view> overrideValue,
                                        const std::filesystem::path& defaultFile) {
  PreferencesChoice choice;
  choice.file = defaultFile;
  if (!overrideValue) {
    return choice;
  }
  if (!hookActive) {
    choice.note = "BITOSCOPE_PREFERENCES is ignored unless test hook is on (BITOSCOPE_TEST_INPUT)";
    return choice;
  }
  if (overrideValue->empty()) {
    choice.file.clear();
    choice.note = "BITOSCOPE_PREFERENCES is set but empty: no preferences file is read or saved";
    return choice;
  }
  std::filesystem::path wanted = display_text::pathOf(*overrideValue);
  if (!wanted.is_absolute()) {
    choice.file.clear();
    choice.note = std::format(
      "BITOSCOPE_PREFERENCES must be absolute path, got '{}': no preferences file is read or saved",
      *overrideValue);
    return choice;
  }
  choice.file = std::move(wanted);
  choice.note = std::format("BITOSCOPE_PREFERENCES: preferences are read from and saved to {}", *overrideValue);
  return choice;
}

}
