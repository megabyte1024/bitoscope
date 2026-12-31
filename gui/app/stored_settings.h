/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <file_worker.h>
#include <logger.h>
#include <preferences.h>
#include <preferences_file.h>

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace bitoscope::gui {

class StoredSettings {
 public:
  using Tell = std::function<std::uint64_t(std::string text)>;

  StoredSettings(const gui_prefs::StartupPreferences& startup, log::Logger& logger, gui_file_work::FileWorker& files,
                 Tell tell);
  StoredSettings(const StoredSettings&) = delete;
  StoredSettings& operator=(const StoredSettings&) = delete;

  bool haveFile() const { return store_ != nullptr; }
  bool fileWasUnreadable() const { return unreadable_; }
  const gui_prefs::Preferences& inFile() const { return inFile_; }

  void store(const gui_prefs::Preferences& preferences);

  std::optional<std::string> fileBeingWritten() const;
  void doNotWait() { notWaitedFor_ = beingWritten(); }

  std::optional<std::uint64_t> messageThatTheyAreNotStored() const { return notStoredMessage_; }

 private:
  using Stored = std::expected<gui_prefs::PreferencesStore::Stored, std::string>;

  bool beingWritten() const { return answered_ != asked_; }
  void stored(std::uint64_t asked, const Stored& result);

  log::Logger& logger_;
  gui_file_work::FileWorker& files_;
  Tell tell_;
  std::shared_ptr<gui_prefs::PreferencesStore> store_;
  bool unreadable_ = false;
  gui_prefs::Preferences inFile_;
  std::uint64_t asked_ = 0;
  std::uint64_t answered_ = 0;
  bool notWaitedFor_ = false;
  std::optional<std::uint64_t> notStoredMessage_;
};

}
