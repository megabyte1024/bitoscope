/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <file_worker.h>
#include <gui_locale.h>
#include <logger.h>
#include <preferences.h>
#include <translator.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "platform_services.h"

namespace bitoscope::gui {

class UiLanguage {
 public:
  UiLanguage(PlatformServices& platform, log::Logger& logger, gui_file_work::FileWorker& files,
             const gui_prefs::Preferences& preferences);
  ~UiLanguage();
  UiLanguage(const UiLanguage&) = delete;
  UiLanguage& operator=(const UiLanguage&) = delete;

  void start(const std::filesystem::path& assetDirectory);
  void preferenceChanged();

  const i18n::Translator& translator() const { return translator_; }
  const std::vector<std::string>& catalogs() const { return catalogs_; }

 private:
  std::string wanted() const;
  void install(LoadedLanguage loaded);

  PlatformServices& platform_;
  log::Logger& logger_;
  gui_file_work::FileWorker& files_;
  const gui_prefs::Preferences& preferences_;
  i18n::Translator translator_;
  std::filesystem::path localeDirectory_;
  std::vector<std::string> preferred_;
  std::vector<std::string> catalogs_;
  std::uint64_t asked_ = 0;
};

}
