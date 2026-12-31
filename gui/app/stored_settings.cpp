/*
 * SPDX-License-Identifier: MIT
 */

#include "stored_settings.h"

#include <utility>

#include "path_text.h"
#include "tr.h"

namespace bitoscope::gui {

using display_text::pathText;

StoredSettings::StoredSettings(const gui_prefs::StartupPreferences& startup, log::Logger& logger,
                               gui_file_work::FileWorker& files, Tell tell)
    : logger_(logger), files_(files), tell_(std::move(tell)), unreadable_(startup.problem.has_value()) {
  if (!startup.fileFound) {
    logger_.log(log::LogLevel::info, "gui", "No preferences file yet: starting with defaults");
  } else if (startup.problem) {
    logger_.logf(log::LogLevel::warning, "gui", "Preferences file could not be used, starting with defaults: {}",
                 *startup.problem);
  }
  for (const std::string& warning : startup.warnings) {
    logger_.logf(log::LogLevel::warning, "gui", "Preferences: {}", warning);
  }
  if (!startup.file.empty()) {
    store_ = std::make_shared<gui_prefs::PreferencesStore>(startup);
  }
  if (startup.fileFound && !startup.problem) {
    inFile_ = startup.preferences;
  }
}

void StoredSettings::store(const gui_prefs::Preferences& preferences) {
  using Then = gui_file_work::FileWorker::Then;
  const std::uint64_t asked = ++asked_;
  if (!store_) {
    stored(asked, std::unexpected(std::string("platform named no configuration directory")));
    return;
  }
  files_.writeNewest(
    pathText(store_->path().filename()),
    [this, asked, store = store_, preferences]() -> Then {
      return [this, asked, result = store->store(preferences)] { stored(asked, result); };
    },
    [this, asked](const std::string& why) { stored(asked, std::unexpected(why)); });
}

void StoredSettings::stored(std::uint64_t asked, const Stored& result) {
  answered_ = asked;
  if (!result) {
    logger_.logf(log::LogLevel::error, "gui", "Preferences were not saved: {}", result.error());
    if (!notStoredMessage_) notStoredMessage_ = tell_(trf("Settings are not stored: {}", result.error()));
    return;
  }
  notStoredMessage_.reset();
  inFile_ = result->inFile;
  logger_.logf(log::LogLevel::info, "gui", "Preferences saved to {}", pathText(store_->path()));
  if (result->unreadableKeptAs) {
    const std::string kept = pathText(*result->unreadableKeptAs);
    logger_.logf(log::LogLevel::warning, "gui", "Stored preferences could not be read and are kept as {}", kept);
    tell_(trf("Stored settings could not be read. Their file is kept as {}", kept));
  }
}

std::optional<std::string> StoredSettings::fileBeingWritten() const {
  if (!beingWritten() || notWaitedFor_) {
    return std::nullopt;
  }
  return pathText(store_->path().filename());
}

}
