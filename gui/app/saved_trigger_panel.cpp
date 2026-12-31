/*
 * SPDX-License-Identifier: MIT
 */

#include "saved_trigger_panel.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <format>
#include <system_error>

#include <numbers_as_text.h>

#include "drawn_parts.h"
#include "path_text.h"
#include "tr.h"
#include "typed_path.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

using typed_text::pathOf;
using display_text::pathText;

namespace {

namespace gt = gui_trigger;
namespace fs = std::filesystem;
using trigger_file::TriggerFile;
using Then = gui_file_work::FileWorker::Then;

constexpr const char* kTriggerFolder = "triggers";
constexpr float kListWidthEm = 22.0f;

std::string shownTriggerName(const TriggerFile& trigger) {
  if (!trigger.name.empty()) return trigger.name;
  return trigger == TriggerFile{} ? tr("New trigger") : tr("Unnamed trigger");
}

PlatformServices::FileDialog dialogOfTriggers(const fs::path& startIn) {
  PlatformServices::FileDialog dialog;
  dialog.fileTypeName = tr("Trigger");
  dialog.allFilesName = tr("All files");
  dialog.folder = startIn;
  dialog.extension = "json";
  return dialog;
}

}

void SavedTriggerPanel::start(const fs::path& assets) { examples_ = assets / kTriggerFolder; }

fs::path SavedTriggerPanel::folder() const {
  const fs::path preferences = parts_.platform.preferencesFile();
  return preferences.empty() ? preferences : preferences.parent_path() / kTriggerFolder;
}

bool SavedTriggerPanel::saves(gui_session::SessionId id) const {
  const EditedTrigger* const edited = parts_.triggerOf(id);
  return (edited != nullptr && edited->writing) || std::ranges::contains(questions_, id, &Question::session);
}

void SavedTriggerPanel::readList() {
  if (shelf_.reading) {
    shelf_.stale = true;
    return;
  }
  shelf_.reading = true;
  parts_.files.read([this, own = folder(), examples = examples_]() -> Then {
    return [this, saved = gt::listTriggers(own), shipped = gt::listTriggers(examples)] { listRead(saved, shipped); };
  }, [this](const std::string& why) { listRead({{}, false, why}, {}); });
}

void SavedTriggerPanel::listRead(gt::TriggerListing own, gt::TriggerListing examples) {
  shelf_.own = std::move(own);
  shelf_.examples = std::move(examples);
  shelf_.read = true;
  shelf_.reading = false;
  if (std::exchange(shelf_.stale, false)) readList();
}

std::vector<std::string> SavedTriggerPanel::listedTexts() const {
  std::vector<std::string> texts;
  const auto add = [&texts](const gt::TriggerListing& listing) {
    const std::vector<std::string> names = gt::listedNames(listing.triggers);
    for (std::size_t i = 0; i < names.size(); ++i) {
      const std::string& problem = listing.triggers[i].problem;
      texts.push_back(problem.empty() ? names[i] : std::format("{} - {}", names[i], problem));
    }
  };
  add(shelf_.own);
  if (!shelf_.examples.triggers.empty()) texts.emplace_back("Examples");
  add(shelf_.examples);
  return texts;
}

void SavedTriggerPanel::choose(gui_session::SessionId id, const fs::path& file) {
  EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr) return;
  const auto stillWanted = [this, id, asked = edited->overtakeOlderLoads()] {
    const EditedTrigger* const now = parts_.triggerOf(id);
    return now != nullptr && now->loads == asked;
  };
  const auto notOpened = [this, file, stillWanted](const std::string& why) {
    if (stillWanted()) parts_.failed(trf("Trigger was not opened: {}", std::format("{}: {}", pathText(file), why)));
  };
  parts_.files.read([this, id, file, stillWanted, notOpened, examples = examples_]() -> Then {
    const bool example = gt::isInFolder(file, examples);
    return [this, id, file, stillWanted, notOpened, example, read = gt::loadTrigger(file)] {
      if (!read) {
        notOpened(read.error());
        return;
      }
      if (!stillWanted()) return;
      TriggerFile trigger = *read;
      if (trigger.name.empty()) trigger.name = pathText(file.stem());
      gt::TakenTrigger taken = gt::takeTrigger(std::move(trigger), example ? fs::path() : file, parts_.laneNames(id));
      if (!example) taken.home.file = *read;
      offer(id, std::move(taken));
    };
  }, notOpened);
}

void SavedTriggerPanel::offer(gui_session::SessionId id, gt::TakenTrigger next) {
  EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr) return;
  edited->overtakeOlderLoads();
  if (!edited->hasUnsavedChanges()) {
    apply(id, std::move(next));
    return;
  }
  ask({.kind = Question::Kind::Unsaved, .session = id, .next = std::move(next)});
}

void SavedTriggerPanel::apply(gui_session::SessionId id, gt::TakenTrigger next) {
  EditedTrigger* const edited = parts_.triggerOf(id);
  const gui_session::Session* session = parts_.sessions.find(id);
  if (edited == nullptr || session == nullptr) return;
  log::Logger& logger = parts_.logger;
  if (parts_.locked(id)) {
    logger.logf(log::LogLevel::warning, "trigger", "{}: trigger was not changed: capture is running", session->name);
    return;
  }
  edited->trigger = std::move(next.trigger);
  edited->home = std::move(next.home);
  edited->view = TriggerViewState{};
  if (const auto& shared = next.lanes.shared) {
    edited->view.linesNote = trf("Lines keep channels of file: {0} and {1} would share channel {2}", shared->one,
                                 shared->other, shared->channel);
  }
  edited->view.openLines = !next.lanes.moved.empty() || next.lanes.shared;
  if (next.fromSignal) {
    logger.logf(log::LogLevel::info, "trigger", "{}: trigger taken from signal", session->name);
    parts_.takenFromSignal(id);
  } else if (edited->trigger != TriggerFile{}) {
    logger.logf(log::LogLevel::info, "trigger", "{}: trigger '{}' loaded{}", session->name, edited->trigger.name,
                edited->home.path.empty() ? std::string() : std::format(" from {}", edited->home.path));
  }
  for (const gt::MovedLine& line : next.lanes.moved) {
    logger.logf(log::LogLevel::info, "trigger", "{}: {} is on channel {} here", session->name, line.name, line.channel);
  }
  if (!edited->view.linesNote.empty()) {
    logger.logf(log::LogLevel::info, "trigger", "{}: {}", session->name, edited->view.linesNote);
  }
  parts_.storeSettings();
}

void SavedTriggerPanel::save(gui_session::SessionId id, std::optional<gt::TakenTrigger> next) {
  const EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr) return;
  if (edited->home.path.empty()) {
    Question question{.kind = Question::Kind::SaveName, .session = id, .next = std::move(next)};
    std::snprintf(question.text.data(), question.text.size(), "%s", edited->trigger.name.c_str());
    ask(std::move(question));
    return;
  }
  Write own;
  own.session = id;
  own.file = pathOf(edited->home.path);
  own.trigger = edited->trigger;
  own.known = edited->home.file;
  own.next = std::move(next);
  write(own);
}

void SavedTriggerPanel::write(const Write& write) {
  if (EditedTrigger* const edited = parts_.triggerOf(write.session)) edited->writing = true;
  const auto notSaved = [this, write](const std::string& why) { written(write, std::unexpected(why)); };
  parts_.files.write(pathText(write.file.filename()), [this, write]() -> Then {
    const bool replace = write.replace || gui_file_work::agreedToReplace({write.file, write.dialogAskedIfThere});
    return [this, write, result = gt::saveTrigger(write.file, write.trigger, write.known, replace)] {
      written(write, result);
    };
  }, notSaved);
}

void SavedTriggerPanel::written(const Write& write, const std::expected<gt::Saved, std::string>& result) {
  EditedTrigger* const edited = parts_.triggerOf(write.session);
  if (edited != nullptr) edited->writing = false;
  if (!result) {
    parts_.failed(trf("Trigger was not saved: {}", result.error()));
    return;
  }
  if (edited == nullptr) return;
  if (*result != gt::Saved::Done) {
    const bool exists = *result == gt::Saved::Exists;
    ask({.kind = exists ? Question::Kind::Replace : Question::Kind::Changed, .session = write.session, .write = write});
    return;
  }
  gt::TriggerHome& home = edited->home;
  home.path = pathText(write.file);
  home.fromFile = true;
  home.file = write.trigger;
  home.loaded = write.trigger;
  edited->trigger.name = write.trigger.name;
  edited->history.fileChanged(home, edited->trigger.name);
  parts_.logger.logf(log::LogLevel::info, "trigger", "trigger saved to {}", home.path);
  parts_.storeSettings();
  readList();
  if (write.next) apply(write.session, *write.next);
}

void SavedTriggerPanel::rename(gui_session::SessionId id, std::string name) {
  EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr || name.empty()) return;
  if (edited->home.path.empty()) {
    edited->trigger.name = std::move(name);
    parts_.storeSettings();
    return;
  }
  const fs::path file = pathOf(edited->home.path);
  const auto notRenamed = [this](const std::string& why) { parts_.failed(trf("Trigger was not renamed: {}", why)); };
  parts_.files.write(pathText(file.filename()), [this, id, file, name, notRenamed, known = edited->home.file]() -> Then {
    return [this, id, name, notRenamed, result = gt::renameTrigger(file, name, known)] {
      if (!result) {
        notRenamed(result.error());
        return;
      }
      EditedTrigger* const now = parts_.triggerOf(id);
      if (now == nullptr) return;
      now->trigger.name = name;
      gt::TriggerHome& renamed = now->home;
      renamed.path = pathText(result->file);
      if (renamed.file) renamed.file->name = name;
      if (renamed.loaded) renamed.loaded->name = name;
      now->history.fileChanged(renamed, name);
      parts_.logger.logf(log::LogLevel::info, "trigger", "trigger renamed to {}", renamed.path);
      parts_.storeSettings();
      readList();
    };
  }, notRenamed);
}

void SavedTriggerPanel::remove(gui_session::SessionId id) {
  const EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr || edited->home.path.empty()) return;
  const fs::path file = pathOf(edited->home.path);
  const auto notDeleted = [this](const std::string& why) { parts_.failed(trf("Trigger was not deleted: {}", why)); };
  parts_.files.write(pathText(file.filename()), [this, id, file, notDeleted]() -> Then {
    return [this, id, file, notDeleted, result = gt::removeTrigger(file)] {
      if (!result) {
        notDeleted(result.error());
        return;
      }
      if (EditedTrigger* const now = parts_.triggerOf(id)) {
        now->home.path.clear();
        now->home.file.reset();
        now->home.loaded.reset();
        now->history.fileChanged(now->home, now->trigger.name);
      }
      parts_.logger.logf(log::LogLevel::info, "trigger", "trigger file deleted: {}", pathText(file));
      parts_.storeSettings();
      readList();
    };
  }, notDeleted);
}

void SavedTriggerPanel::openFolder() {
  const auto notOpened = [this, own = folder()](const std::string& why) {
    parts_.failed(trf("Folder could not be opened: {}", std::format("{}: {}", pathText(own), why)));
  };
  parts_.files.read([own = folder(), notOpened, &platform = parts_.platform]() -> Then {
    std::error_code error;
    fs::create_directories(own, error);
    const std::expected<void, std::string> opened = error ? std::unexpected(error.message()) : platform.openFolder(own);
    return [notOpened, opened] {
      if (!opened) notOpened(opened.error());
    };
  }, notOpened);
}

void SavedTriggerPanel::askToOpen(gui_session::SessionId id) {
  parts_.dialogs.ask({.onlyOnceAs = std::format("trigger/open/{}", id),
                      .folder = [this] { return folder(); },
                      .makeFolder = true,
                      .show = [this, id](const fs::path& startIn) { showOpenDialog(id, startIn); }});
}

void SavedTriggerPanel::askToSaveAs(gui_session::SessionId id) {
  parts_.dialogs.ask({.onlyOnceAs = std::format("trigger/save/{}", id),
                      .folder = [this] { return folder(); },
                      .makeFolder = true,
                      .show = [this, id](const fs::path& startIn) { showSaveDialog(id, startIn); }});
}

void SavedTriggerPanel::showOpenDialog(gui_session::SessionId id, const fs::path& startIn) {
  if (parts_.triggerOf(id) == nullptr) return;
  PlatformServices::FileDialog dialog = dialogOfTriggers(startIn);
  dialog.title = tr("Open trigger");
  const auto chosen = parts_.platform.askOpenPath(dialog);
  if (!chosen) {
    parts_.failed(trf("Open dialog could not be shown: {}", chosen.error()));
  } else if (*chosen) {
    choose(id, **chosen);
  }
}

void SavedTriggerPanel::showSaveDialog(gui_session::SessionId id, const fs::path& startIn) {
  const EditedTrigger* const edited = parts_.triggerOf(id);
  if (edited == nullptr) return;
  Write own;
  own.session = id;
  own.trigger = edited->trigger;
  PlatformServices::FileDialog dialog = dialogOfTriggers(startIn);
  dialog.title = tr("Save trigger");
  dialog.fileName = gt::triggerFileName(own.trigger.name);
  const auto chosen = parts_.platform.askSavePath(dialog);
  if (!chosen) {
    parts_.failed(trf("Save dialog could not be shown: {}", chosen.error()));
    return;
  }
  if (!*chosen) return;
  own.file = (*chosen)->path;
  own.dialogAskedIfThere = (*chosen)->dialogAskedIfThere;
  if (gt::isInFolder(own.file, examples_)) {
    parts_.failed(tr("Trigger was not saved: examples are not replaced, choose other folder"));
    return;
  }
  own.trigger.name = gt::nameForFile(own.trigger.name, own.file);
  write(own);
}

void SavedTriggerPanel::drawListEntries(gui_session::SessionId id, const EditedTrigger& edited,
                                        const gt::TriggerListing& listing, int firstId) {
  const std::vector<std::string> names = gt::listedNames(listing.triggers);
  for (std::size_t i = 0; i < names.size(); ++i) {
    const gt::ListedTrigger& entry = listing.triggers[i];
    ImGui::PushID(firstId + static_cast<int>(i));
    ImGui::BeginDisabled(!entry.problem.empty());
    const bool current = pathText(entry.file) == edited.home.path;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##trigger", current)) choose(id, entry.file);
    ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), names[i].c_str());
    ImGui::EndDisabled();
    if (!entry.problem.empty()) tooltip(entry.problem.c_str());
    ImGui::PopID();
  }
  if (listing.more) {
    ImGui::TextDisabled("%s", trf("Only first {} files are listed",
                                  display_text::withThousands(gt::kMostListedTriggers)).c_str());
  }
  if (!listing.problem.empty()) {
    ImGui::TextDisabled("%s", trf("Folder cannot be read: {}", listing.problem).c_str());
  }
}

void SavedTriggerPanel::drawNameRow(gui_session::SessionId id, EditedTrigger& edited) {
  constexpr int kExampleIds = 10'000;
  const ImGuiStyle& style = ImGui::GetStyle();
  const std::string saveLabel = withId(tr("Save"), "trigger_save");
  const std::string moreLabel = withId("...", "trigger_more");
  const float buttons = ImGui::CalcTextSize(tr("Save")).x + ImGui::CalcTextSize("...").x +
                        4 * style.FramePadding.x + 2 * style.ItemSpacing.x;
  std::string shown = shownTriggerName(edited.trigger);
  if (edited.hasUnsavedChanges()) shown += " *";
  ImGui::SetNextItemWidth((std::max)(ImGui::GetContentRegionAvail().x - buttons, ImGui::GetFontSize() * 4.0f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * kListWidthEm, 0), ImVec2(FLT_MAX, FLT_MAX));
  if (ImGui::BeginCombo("##name", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
    if (ImGui::IsWindowAppearing()) readList();
    if (!shelf_.read) {
      ImGui::TextDisabled("%s", tr("Reading..."));
    } else {
      if (shelf_.own.triggers.empty()) ImGui::TextDisabled("%s", tr("No saved trigger"));
      drawListEntries(id, edited, shelf_.own, 0);
      if (!shelf_.examples.triggers.empty()) {
        ImGui::SeparatorText(tr("Examples"));
        drawListEntries(id, edited, shelf_.examples, kExampleIds);
      }
    }
    ImGui::EndCombo();
  }
  if (!edited.home.path.empty()) tooltip(edited.home.path.c_str());
  ImGui::SameLine();
  ImGui::BeginDisabled(edited.trigger.row.steps.empty());
  if (ImGui::Button(saveLabel.c_str())) save(id);
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button(moreLabel.c_str())) ImGui::OpenPopup("trigger_menu");
  if (!ImGui::BeginPopup("trigger_menu")) return;
  const bool empty = edited.trigger == TriggerFile{};
  if (ImGui::MenuItem(withId(tr("Save as..."), "save_as").c_str(), nullptr, false, !edited.trigger.row.steps.empty())) {
    askToSaveAs(id);
  }
  if (ImGui::MenuItem(withId(tr("Rename..."), "rename").c_str(), nullptr, false, !empty)) {
    Question question{.kind = Question::Kind::Rename, .session = id};
    std::snprintf(question.text.data(), question.text.size(), "%s", edited.trigger.name.c_str());
    ask(std::move(question));
  }
  if (ImGui::MenuItem(withId(tr("Delete..."), "delete").c_str(), nullptr, false, !edited.home.path.empty())) {
    ask({.kind = Question::Kind::Delete, .session = id});
  }
  ImGui::Separator();
  if (ImGui::MenuItem(withId(tr("Open file..."), "open_file").c_str())) {
    askToOpen(id);
  }
  if (ImGui::MenuItem(withId(tr("Open folder"), "open_folder").c_str())) openFolder();
  ImGui::Separator();
  if (ImGui::MenuItem(withId(tr("New trigger"), "new").c_str())) offer(id, {});
  ImGui::EndPopup();
}

void SavedTriggerPanel::drawLines(EditedTrigger& edited, std::span<const TriggerLane> lanes, bool locked, bool dark) {
  TriggerViewState& state = edited.view;
  const std::vector<trigger_row::Line>& lines = edited.trigger.row.lines;
  if (!edited.home.fromFile || lines.empty()) return;
  const bool missing = std::ranges::any_of(lines, [&lanes](const trigger_row::Line& line) {
    return line.deviceChannel >= lanes.size() || !lanes[line.deviceChannel].captured;
  });
  if (state.openLines) ImGui::SetNextItemOpen(*std::exchange(state.openLines, std::nullopt));
  if (missing && !state.linesMissing) ImGui::SetNextItemOpen(true);
  state.linesMissing = missing;
  if (!ImGui::CollapsingHeader(withId(tr("Lines"), "lines").c_str())) return;
  if (!state.linesNote.empty()) ImGui::TextWrapped("%s", state.linesNote.c_str());
  ImGui::BeginDisabled(locked);
  const float em = ImGui::GetFontSize();
  const float chip = em * 0.8f;
  const float nameColumn = em * 7.0f;
  std::optional<std::pair<trigger_row::LineId, std::uint32_t>> picked;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::uint32_t channel = lines[i].deviceChannel;
    const bool captured = channel < lanes.size() && lanes[channel].captured;
    ImGui::PushID(static_cast<int>(i));
    const char* const name = lines[i].name.c_str();
    const ImVec2 nameAt(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + ImGui::GetStyle().FramePadding.y);
    const float nameWidth = nameColumn - ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x;
    const float nameRight = nameAt.x + nameWidth;
    const float nameBottom = nameAt.y + ImGui::GetTextLineHeight();
    ImGui::Dummy(ImVec2(nameWidth, ImGui::GetFrameHeight()));
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), nameAt, ImVec2(nameRight, nameBottom), nameRight, name, nullptr,
                              nullptr);
    if (ImGui::CalcTextSize(name).x > nameWidth && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
      ImGui::SetTooltip("%s", name);
    }
    ImGui::SameLine(nameColumn);
    ImGui::SetNextItemWidth(-FLT_MIN);
    const std::string preview =
      captured ? std::format("{} {}", channel, lanes[channel].name) : trf("channel {}", channel);
    if (ImGui::BeginCombo("##channel", preview.c_str())) {
      for (const TriggerLane& lane : lanes) {
        if (!lane.captured) continue;
        ImGui::PushID(static_cast<int>(lane.channel));
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##line", lane.channel == channel)) {
          picked = std::pair{static_cast<trigger_row::LineId>(i), lane.channel};
        }
        drawChannelChoice(at, chip, lane.channel, lane.name, lane.color, dark);
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if (!captured) {
      ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
      ImGui::TextWrapped("%s", trigger_row::notCapturedText(lines[i]).c_str());
      ImGui::PopStyleColor();
    }
    ImGui::PopID();
  }
  if (picked && gt::setLineChannel(edited.trigger, picked->first, picked->second)) {
    state.linesNote.clear();
    parts_.storeSettings();
  }
  ImGui::EndDisabled();
}

void SavedTriggerPanel::ask(Question question) {
  question.number = ++questionsAsked_;
  questions_.push_back(std::move(question));
}

std::vector<gui_popup::Question> SavedTriggerPanel::questions() {
  std::erase_if(questions_, [this](const Question& question) { return parts_.triggerOf(question.session) == nullptr; });
  std::vector<gui_popup::Question> asked;
  for (const Question& question : questions_) {
    asked.push_back({.key = std::format("trigger/{}", question.number),
                     .title = withId(titleOf(question.kind), "trigger/question"),
                     .content = [this, number = question.number] { drawQuestion(number); }});
  }
  return asked;
}

const char* SavedTriggerPanel::titleOf(Question::Kind kind) {
  using Kind = Question::Kind;
  switch (kind) {
  case Kind::Unsaved:
    return tr("Save unsaved changes?");
  case Kind::SaveName:
    return tr("Save trigger");
  case Kind::Rename:
    return tr("Rename trigger");
  case Kind::Replace:
    return tr("Replace");
  case Kind::Changed:
    return tr("File changed");
  case Kind::Delete:
    break;
  }
  return tr("Delete trigger");
}

void SavedTriggerPanel::drawQuestion(std::uint64_t number) {
  using Kind = Question::Kind;
  const auto asked = std::ranges::find(questions_, number, &Question::number);
  Question& question = *asked;
  const Kind kind = question.kind;
  const bool named = kind == Kind::SaveName || kind == Kind::Rename;
  bool entered = false;
  if (kind != Kind::Unsaved) drawSessionOfQuestion(parts_.sessions, question.session);
  switch (kind) {
  case Kind::Unsaved: {
    const std::string& name = parts_.sessions.find(question.session)->name;
    const bool isNew = !question.next || question.next->trigger == TriggerFile{};
    ImGui::TextWrapped("%s", (isNew ? trf("Trigger in {} is not saved. New trigger replaces it.", name)
                                    : trf("Trigger in {} is not saved. Other trigger replaces it.", name))
                               .c_str());
    break;
  }
  case Kind::SaveName:
  case Kind::Rename:
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    entered = ImGui::InputTextWithHint("##trigger_name", tr("Name of trigger"), question.text.data(),
                                       question.text.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    break;
  case Kind::Replace:
    ImGui::TextWrapped("%s", trf("Replace {}?", pathText(question.write.file.filename())).c_str());
    break;
  case Kind::Changed:
    ImGui::TextWrapped("%s", tr("File was changed meanwhile: replace it?"));
    ImGui::TextWrapped("%s", pathText(question.write.file).c_str());
    break;
  case Kind::Delete:
    ImGui::TextWrapped("%s", trf("Delete file {}? Trigger stays in this session, not saved.",
                                 parts_.triggerOf(question.session)->home.path).c_str());
    break;
  }
  ImGui::Separator();
  const char* const yes = kind == Kind::Unsaved || kind == Kind::SaveName ? tr("Save")
                          : kind == Kind::Rename                          ? tr("Rename")
                          : kind == Kind::Delete                          ? tr("Delete")
                                                                          : tr("Replace");
  ImGui::BeginDisabled(named && question.text[0] == '\0');
  const bool accepted = ImGui::Button(withId(yes, "yes").c_str()) || (entered && question.text[0] != '\0');
  ImGui::EndDisabled();
  bool dontSave = false;
  if (kind == Kind::Unsaved) {
    ImGui::SameLine();
    dontSave = ImGui::Button(withId(tr("Don't save"), "no").c_str());
  }
  ImGui::SameLine();
  const bool cancel = ImGui::Button(withId(tr("Cancel"), "cancel").c_str()) || ImGui::IsKeyPressed(ImGuiKey_Escape);
  if (accepted || dontSave || cancel) {
    Question closed = std::move(question);
    questions_.erase(asked);
    if (accepted) {
      answered(std::move(closed));
    } else if (dontSave && closed.next) {
      apply(closed.session, std::move(*closed.next));
    }
  }
}

void SavedTriggerPanel::answered(Question question) {
  using Kind = Question::Kind;
  const EditedTrigger* const edited = parts_.triggerOf(question.session);
  if (edited == nullptr) return;
  switch (question.kind) {
  case Kind::Unsaved:
    save(question.session, std::move(question.next));
    break;
  case Kind::SaveName: {
    if (folder().empty()) {
      parts_.failed(tr("Trigger was not saved: platform named no configuration directory"));
      break;
    }
    Write named;
    named.session = question.session;
    named.trigger = edited->trigger;
    named.trigger.name = question.text.data();
    named.file = folder() / pathOf(gt::triggerFileName(named.trigger.name));
    named.next = std::move(question.next);
    write(named);
    break;
  }
  case Kind::Rename:
    rename(question.session, question.text.data());
    break;
  case Kind::Replace:
  case Kind::Changed:
    question.write.replace = true;
    write(question.write);
    break;
  case Kind::Delete:
    remove(question.session);
    break;
  }
}

}
