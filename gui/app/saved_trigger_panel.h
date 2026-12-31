/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <file_worker.h>
#include <logger.h>
#include <question_queue.h>
#include <saved_triggers.h>
#include <session_list.h>
#include <trigger_json.h>
#include <trigger_store.h>

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "edited_trigger.h"
#include "file_dialogs.h"
#include "platform_services.h"
#include "trigger_card.h"

namespace bitoscope::gui {

class SavedTriggerPanel {
 public:
  struct Parts {
    PlatformServices& platform;
    log::Logger& logger;
    gui_file_work::FileWorker& files;
    FileDialogs& dialogs;
    const gui_session::SessionList& sessions;
    std::function<EditedTrigger*(gui_session::SessionId id)> triggerOf;
    std::function<bool(gui_session::SessionId id)> locked;
    std::function<std::vector<std::string>(gui_session::SessionId id)> laneNames;
    std::function<void(gui_session::SessionId id)> takenFromSignal;
    std::function<void()> storeSettings;
    std::function<void(const std::string& text)> failed;
  };

  explicit SavedTriggerPanel(Parts parts) : parts_(std::move(parts)) {}
  SavedTriggerPanel(const SavedTriggerPanel&) = delete;
  SavedTriggerPanel& operator=(const SavedTriggerPanel&) = delete;

  void start(const std::filesystem::path& assets);

  std::filesystem::path folder() const;
  std::vector<std::string> listedTexts() const;

  void offer(gui_session::SessionId id, gui_trigger::TakenTrigger next);
  void save(gui_session::SessionId id) { save(id, std::nullopt); }
  bool saves(gui_session::SessionId id) const;
  void askToOpen(gui_session::SessionId id);
  void askToSaveAs(gui_session::SessionId id);

  std::vector<gui_popup::Question> questions();
  void dropQuestions() { questions_.clear(); }

  void drawNameRow(gui_session::SessionId id, EditedTrigger& edited);
  void drawLines(EditedTrigger& edited, std::span<const TriggerLane> lanes, bool locked, bool dark);

 private:
  struct Shelf {
    gui_trigger::TriggerListing own;
    gui_trigger::TriggerListing examples;
    bool read = false;
    bool reading = false;
    bool stale = false;
  };
  struct Write {
    gui_session::SessionId session = 0;
    std::filesystem::path file;
    trigger_file::TriggerFile trigger;
    std::optional<trigger_file::TriggerFile> known;
    bool dialogAskedIfThere = false;
    bool replace = false;
    std::optional<gui_trigger::TakenTrigger> next;
  };
  struct Question {
    enum class Kind { Unsaved, SaveName, Rename, Replace, Changed, Delete };
    Kind kind = Kind::Unsaved;
    gui_session::SessionId session = 0;
    std::optional<gui_trigger::TakenTrigger> next{};
    Write write{};
    std::array<char, 128> text{};
    std::uint64_t number = 0;
  };

  void readList();
  void listRead(gui_trigger::TriggerListing own, gui_trigger::TriggerListing examples);
  void showOpenDialog(gui_session::SessionId id, const std::filesystem::path& startIn);
  void showSaveDialog(gui_session::SessionId id, const std::filesystem::path& startIn);
  void choose(gui_session::SessionId id, const std::filesystem::path& file);
  void apply(gui_session::SessionId id, gui_trigger::TakenTrigger next);
  void save(gui_session::SessionId id, std::optional<gui_trigger::TakenTrigger> next);
  void write(const Write& write);
  void written(const Write& write, const std::expected<gui_trigger::Saved, std::string>& result);
  void rename(gui_session::SessionId id, std::string name);
  void remove(gui_session::SessionId id);
  void openFolder();

  static const char* titleOf(Question::Kind kind);
  void ask(Question question);
  void drawQuestion(std::uint64_t number);
  void answered(Question question);
  void drawListEntries(gui_session::SessionId id, const EditedTrigger& edited, const gui_trigger::TriggerListing& listing,
                       int firstId);

  Parts parts_;
  std::filesystem::path examples_;
  Shelf shelf_;
  std::vector<Question> questions_;
  std::uint64_t questionsAsked_ = 0;
};

}
