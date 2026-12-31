/*
 * SPDX-License-Identifier: MIT
 */

#include "ui_language.h"

#include <language_choice.h>

#include <format>
#include <memory>
#include <utility>

#include "tr.h"

namespace bitoscope::gui {

namespace {

using Then = gui_file_work::FileWorker::Then;

std::string listed(const std::vector<std::string>& names) {
  std::string list;
  for (const std::string& name : names) {
    list += list.empty() ? name : std::format(", {}", name);
  }
  return list;
}

}

UiLanguage::UiLanguage(PlatformServices& platform, log::Logger& logger, gui_file_work::FileWorker& files,
                       const gui_prefs::Preferences& preferences)
    : platform_(platform), logger_(logger), files_(files), preferences_(preferences) {
  setTranslator(&translator_);
}

UiLanguage::~UiLanguage() { setTranslator(nullptr); }

std::string UiLanguage::wanted() const {
  return i18n::resolveLanguage(preferences_.language, preferred_, catalogs_);
}

void UiLanguage::start(const std::filesystem::path& assetDirectory) {
  localeDirectory_ = assetDirectory / kLocaleDir;
  preferred_ = platform_.preferredUiLanguages();
  catalogs_ = listCatalogs(localeDirectory_);
  logger_.logf(log::LogLevel::info, "gui", "Preferred UI languages: {}; translations present: {}",
               preferred_.empty() ? "(none reported)" : listed(preferred_),
               catalogs_.empty() ? "none" : listed(catalogs_));
  install(loadLanguage(localeDirectory_, wanted()));
}

void UiLanguage::preferenceChanged() {
  files_.read([this, asked = ++asked_, directory = localeDirectory_, language = wanted()]() -> Then {
    const auto loaded = std::make_shared<LoadedLanguage>(loadLanguage(directory, language));
    return [this, asked, loaded] {
      const bool newestAnswer = asked == asked_;
      if (newestAnswer && loaded->language != translator_.language()) {
        install(std::move(*loaded));
      }
    };
  });
}

void UiLanguage::install(LoadedLanguage loaded) {
  if (loaded.problem) {
    logger_.log(log::LogLevel::warning, "gui", *loaded.problem);
  }
  translator_.install(std::move(loaded.catalog), loaded.language);
  logger_.logf(log::LogLevel::info, "gui", "Language: {}{}", loaded.language,
               preferences_.language.empty() ? " (following system)" : "");
}

}
