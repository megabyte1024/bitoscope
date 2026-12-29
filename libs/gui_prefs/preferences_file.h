/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "preferences.h"
#include "preferences_json.h"

namespace bitoscope::gui_prefs {

std::expected<Preferences, std::string> loadPreferences(const std::filesystem::path& path,
                                                        std::vector<std::string>* warnings = nullptr);

struct StartupPreferences {
  std::filesystem::path file;
  Preferences preferences;
  bool fileFound = false;
  std::optional<std::string> problem;
  std::vector<std::string> warnings;
};
StartupPreferences loadPreferencesOrDefaults(const std::filesystem::path& path);

bool bringsTriggerBack(const Preferences& inFile, const std::string& session, std::string_view trigger);

class PreferencesStore {
 public:
  struct Stored {
    Preferences inFile;
    std::optional<std::filesystem::path> unreadableKeptAs;
  };

  explicit PreferencesStore(const StartupPreferences& startup);
  PreferencesStore(std::filesystem::path path, Preferences loaded);

  const std::filesystem::path& path() const { return path_; }
  std::expected<Stored, std::string> store(const Preferences& preferences);

  std::function<void()> beforeReplacingForTest;

 private:
  Stored told(const Preferences& preferences, std::string_view text, Stored result);

  std::filesystem::path path_;
  std::mutex mutex_;
  Preferences told_;
  bool layoutIsKnown_ = true;
};

}
