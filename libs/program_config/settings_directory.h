/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace bitoscope::program_config {

enum class Platform { windows, linuxXdg, macos };

struct SettingsFacts {
  Platform platform = Platform::windows;
  std::optional<std::string> roamingAppData;
  std::optional<std::string> xdgConfigHome;
  std::optional<std::string> home;
};

std::filesystem::path settingsDirectory(const SettingsFacts& facts);

SettingsFacts systemSettingsFacts();

}
