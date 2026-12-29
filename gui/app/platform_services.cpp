/*
 * SPDX-License-Identifier: MIT
 */

#include "platform_services.h"

#include <utility>

namespace bitoscope::gui {

std::filesystem::path PlatformServices::configDirectory() {
  return ownPreferencesFile_ ? ownPreferencesFile_->parent_path() : systemConfigDirectory();
}

std::filesystem::path PlatformServices::preferencesFile() {
  if (ownPreferencesFile_) return *ownPreferencesFile_;
  const std::filesystem::path directory = systemConfigDirectory();
  return directory.empty() ? directory : directory / "preferences.json";
}

void PlatformServices::setPreferencesFile(std::filesystem::path file) { ownPreferencesFile_ = std::move(file); }

}
