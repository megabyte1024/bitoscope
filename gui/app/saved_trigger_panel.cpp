/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <format>
#include <string>
#include <system_error>
#include <utility>

#include <numbers_as_text.h>
#include <popup.h>

#include "drawn_parts.h"
#include "path_text.h"
#include "platform_services.h"
#include "theme.h"
#include "tr.h"

namespace bitoscope::gui {

using display_text::pathOf;
using display_text::pathText;

namespace {

namespace gt = gui_trigger;
namespace fs = std::filesystem;
using trigger_file::TriggerFile;
using Then = gui_file_work::FileWorker::Then;

constexpr const char* kTriggerFolder = "triggers";
constexpr float kListWidthEm = 22.0f;

void tooltipAlways(const std::string& text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", text.c_str());
  }
}

std::string shownTriggerName(const TriggerFile& trigger) {
  if (!trigger.name.empty()) return trigger.name;
  return trigger == TriggerFile{} ? tr("New trigger") : tr("Unnamed trigger");
}

}

bool GuiApp::savesTrigger(gui_session::SessionId id, const SessionUi& ui) const {
  return ui.writingTrigger || std::ranges::contains(triggerQuestions_, id, &TriggerQuestion::session);
}

void GuiApp::askAboutTrigger(TriggerQuestion question) {
  question.number = ++questionsAsked_;
  triggerQuestions_.push_back(std::move(question));
}

fs::path GuiApp::triggerFolder() {
  const fs::path preferences = preferencesPath();
  return preferences.empty() ? preferences : preferences.parent_path() / kTriggerFolder;
}

fs::path GuiApp::exampleFolder() const { return assetDir_ / kTriggerFolder; }

void GuiApp::readTriggerList() {
  if (triggerShelf_.reading) {
    triggerShelf_.stale = true;
    return;
  }
  triggerShelf_.reading = true;
  fileWorker_->read([this, folder = triggerFolder(), examples = exampleFolder()]() -> Then {
    return [this, own = gt::listTriggers(folder), shipped = gt::listTriggers(examples)] {
      triggerListRead(own, shipped);
    };
  }, [this](const std::string& why) { triggerListRead({{}, false, why}, {}); });
}

void GuiApp::triggerListRead(gt::TriggerListing own, gt::TriggerListing examples) {
  triggerShelf_.own = std::move(own);
  triggerShelf_.examples = std::move(examples);
  triggerShelf_.read = true;
  triggerShelf_.reading = false;
  if (std::exchange(triggerShelf_.stale, false)) readTriggerList();
}

std::vector<std::string> GuiApp::listedTriggerTexts() const {
  std::vector<std::string> texts;
  const auto add = [&texts](const gt::TriggerListing& listing) {
    const std::vector<std::string> names = gt::listedNames(listing.triggers);
    for (std::size_t i = 0; i < names.size(); ++i) {
      const std::string& problem = listing.triggers[i].problem;
      texts.push_back(problem.empty() ? names[i] : std::format("{} - {}", names[i], problem));
    }
  };
  add(triggerShelf_.own);
  if (!triggerShelf_.examples.triggers.empty()) texts.emplace_back("Examples");
  add(triggerShelf_.examples);
  return texts;
}

void GuiApp::triggerFailed(const std::string& text) {
  logger_.log(log::LogLevel::error, "trigger", text);
  tell(text);
}

void GuiApp::chooseTrigger(gui_session::SessionId id, const fs::path& file) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) return;
  const std::uint64_t asked = ui->second.overtakeOlderTriggerLoads();
  const auto notOpened = [this, id, file, asked](const std::string& why) {
    const auto found = sessionUi_.find(id);
    if (found == sessionUi_.end() || found->second.triggerLoads != asked) return;
    triggerFailed(trf("Trigger was not opened: {}", std::format("{}: {}", pathText(file), why)));
  };
  fileWorker_->read([this, id, file, asked, notOpened, examples = exampleFolder()]() -> Then {
    const bool example = gt::isInFolder(file, examples);
    return [this, id, file, asked, notOpened, example, read = gt::loadTrigger(file)] {
      const auto found = sessionUi_.find(id);
      if (found == sessionUi_.end() || found->second.triggerLoads != asked) return;
      if (!read) {
        notOpened(read.error());
        return;
      }
      TriggerFile trigger = *read;
      if (trigger.name.empty()) trigger.name = pathText(file.stem());
      gt::TakenTrigger taken =
        gt::takeTrigger(std::move(trigger), example ? fs::path() : file, givenLaneNames(found->second));
      if (!example) taken.home.file = *read;
      offerTrigger(id, std::move(taken));
    };
  }, notOpened);
}

void GuiApp::offerTrigger(gui_session::SessionId id, gt::TakenTrigger next) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) return;
  ui->second.overtakeOlderTriggerLoads();
  if (!gt::hasUnsavedChanges(ui->second.trigger, ui->second.triggerHome)) {
    applyTrigger(id, std::move(next));
    return;
  }
  askAboutTrigger({.kind = TriggerQuestion::Kind::Unsaved, .session = id, .next = std::move(next)});
}

void GuiApp::applyTrigger(gui_session::SessionId id, gt::TakenTrigger next) {
  const auto found = sessionUi_.find(id);
  const gui_session::Session* session = sessions_.find(id);
  if (found == sessionUi_.end() || session == nullptr) return;
  SessionUi& ui = found->second;
  if (runsOrRepeats(ui)) {
    logger_.logf(log::LogLevel::warning, "trigger", "{}: trigger was not changed: capture is running",
                 session->name);
    return;
  }
  ui.trigger = std::move(next.trigger);
  ui.triggerHome = std::move(next.home);
  ui.triggerView = TriggerViewState{};
  if (const auto& shared = next.lanes.shared) {
    ui.triggerView.linesNote = trf("Lines keep channels of file: {0} and {1} would share channel {2}", shared->one,
                                   shared->other, shared->channel);
  }
  ui.triggerView.openLines = !next.lanes.moved.empty() || next.lanes.shared;
  if (next.fromSignal) {
    logger_.logf(log::LogLevel::info, "trigger", "{}: trigger taken from signal", session->name);
    if (ui.pieceTake) ui.pieceTake->close();
    showTriggerView(ui);
  } else if (ui.trigger != TriggerFile{}) {
    logger_.logf(log::LogLevel::info, "trigger", "{}: trigger '{}' loaded{}", session->name, ui.trigger.name,
                 ui.triggerHome.path.empty() ? std::string() : std::format(" from {}", ui.triggerHome.path));
  }
  for (const gt::MovedLine& line : next.lanes.moved) {
    logger_.logf(log::LogLevel::info, "trigger", "{}: {} is on channel {} here", session->name, line.name,
                 line.channel);
  }
  if (!ui.triggerView.linesNote.empty()) {
    logger_.logf(log::LogLevel::info, "trigger", "{}: {}", session->name, ui.triggerView.linesNote);
  }
  savePreferencesNow();
}

void GuiApp::saveTriggerOf(gui_session::SessionId id, std::optional<gt::TakenTrigger> next) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end()) return;
  const gt::TriggerHome& home = ui->second.triggerHome;
  if (home.path.empty()) {
    TriggerQuestion question{.kind = TriggerQuestion::Kind::SaveName, .session = id, .next = std::move(next)};
    std::snprintf(question.text.data(), question.text.size(), "%s", ui->second.trigger.name.c_str());
    askAboutTrigger(std::move(question));
    return;
  }
  TriggerWrite write;
  write.session = id;
  write.file = pathOf(home.path);
  write.trigger = ui->second.trigger;
  write.known = home.file;
  write.next = std::move(next);
  writeOwnTrigger(write);
}

void GuiApp::writeOwnTrigger(const TriggerWrite& write) {
  if (const auto ui = sessionUi_.find(write.session); ui != sessionUi_.end()) ui->second.writingTrigger = true;
  const auto notSaved = [this, write](const std::string& why) { triggerWritten(write, std::unexpected(why)); };
  fileWorker_->write(pathText(write.file.filename()), [this, write]() -> Then {
    const bool replace = write.replace || gui_file_work::agreedToReplace({write.file, write.dialogAskedIfThere});
    return [this, write, result = gt::saveTrigger(write.file, write.trigger, write.known, replace)] {
      triggerWritten(write, result);
    };
  }, notSaved);
}

void GuiApp::triggerWritten(const TriggerWrite& write, const std::expected<gt::Saved, std::string>& result) {
  const auto found = sessionUi_.find(write.session);
  if (found != sessionUi_.end()) found->second.writingTrigger = false;
  if (!result) {
    triggerFailed(trf("Trigger was not saved: {}", result.error()));
    return;
  }
  if (found == sessionUi_.end()) return;
  if (*result != gt::Saved::Done) {
    const bool exists = *result == gt::Saved::Exists;
    askAboutTrigger({.kind = exists ? TriggerQuestion::Kind::Replace : TriggerQuestion::Kind::Changed,
                     .session = write.session,
                     .write = write});
    return;
  }
  SessionUi& ui = found->second;
  gt::TriggerHome& home = ui.triggerHome;
  home.path = pathText(write.file);
  home.fromFile = true;
  home.file = write.trigger;
  home.loaded = write.trigger;
  ui.trigger.name = write.trigger.name;
  ui.triggerHistory.fileChanged(home, ui.trigger.name);
  logger_.logf(log::LogLevel::info, "trigger", "trigger saved to {}", home.path);
  savePreferencesNow();
  readTriggerList();
  if (write.next) applyTrigger(write.session, *write.next);
}

void GuiApp::renameTriggerOf(gui_session::SessionId id, std::string name) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end() || name.empty()) return;
  const gt::TriggerHome& home = ui->second.triggerHome;
  if (home.path.empty()) {
    ui->second.trigger.name = std::move(name);
    savePreferencesNow();
    return;
  }
  const fs::path file = pathOf(home.path);
  const auto notRenamed = [this](const std::string& why) { triggerFailed(trf("Trigger was not renamed: {}", why)); };
  fileWorker_->write(pathText(file.filename()), [this, id, file, name, notRenamed, known = home.file]() -> Then {
    return [this, id, name, notRenamed, result = gt::renameTrigger(file, name, known)] {
      if (!result) {
        notRenamed(result.error());
        return;
      }
      const auto found = sessionUi_.find(id);
      if (found == sessionUi_.end()) return;
      found->second.trigger.name = name;
      gt::TriggerHome& renamed = found->second.triggerHome;
      renamed.path = pathText(result->file);
      if (renamed.file) renamed.file->name = name;
      if (renamed.loaded) renamed.loaded->name = name;
      found->second.triggerHistory.fileChanged(renamed, name);
      logger_.logf(log::LogLevel::info, "trigger", "trigger renamed to {}", renamed.path);
      savePreferencesNow();
      readTriggerList();
    };
  }, notRenamed);
}

void GuiApp::deleteTriggerOf(gui_session::SessionId id) {
  const auto ui = sessionUi_.find(id);
  if (ui == sessionUi_.end() || ui->second.triggerHome.path.empty()) return;
  const fs::path file = pathOf(ui->second.triggerHome.path);
  const auto notDeleted = [this](const std::string& why) { triggerFailed(trf("Trigger was not deleted: {}", why)); };
  fileWorker_->write(pathText(file.filename()), [this, id, file, notDeleted]() -> Then {
    return [this, id, file, notDeleted, result = gt::removeTrigger(file)] {
      if (!result) {
        notDeleted(result.error());
        return;
      }
      if (const auto found = sessionUi_.find(id); found != sessionUi_.end()) {
        gt::TriggerHome& home = found->second.triggerHome;
        home.path.clear();
        home.file.reset();
        home.loaded.reset();
        found->second.triggerHistory.fileChanged(home, found->second.trigger.name);
      }
      logger_.logf(log::LogLevel::info, "trigger", "trigger file deleted: {}", pathText(file));
      savePreferencesNow();
      readTriggerList();
    };
  }, notDeleted);
}

void GuiApp::openTriggerFolder() {
  const fs::path folder = triggerFolder();
  const auto notOpened = [this, folder](const std::string& why) {
    triggerFailed(trf("Folder could not be opened: {}", std::format("{}: {}", pathText(folder), why)));
  };
  fileWorker_->read([folder, notOpened, &platform = platform_]() -> Then {
    std::error_code error;
    fs::create_directories(folder, error);
    const std::expected<void, std::string> opened =
      error ? std::unexpected(error.message()) : platform.openFolder(folder);
    return [notOpened, opened] {
      if (!opened) notOpened(opened.error());
    };
  }, notOpened);
}

void GuiApp::runTriggerDialog(const FileRequest& request) {
  const auto ui = sessionUi_.find(request.session);
  if (ui == sessionUi_.end()) return;
  PlatformServices::FileDialog dialog;
  dialog.fileTypeName = tr("Trigger");
  dialog.allFilesName = tr("All files");
  dialog.folder = *request.folder;
  dialog.extension = "json";
  if (request.kind == FileRequest::Kind::OpenTrigger) {
    dialog.title = tr("Open trigger");
    const auto chosen = platform_.askOpenPath(dialog);
    if (!chosen) {
      triggerFailed(trf("Open dialog could not be shown: {}", chosen.error()));
    } else if (*chosen) {
      chooseTrigger(request.session, **chosen);
    }
    return;
  }
  TriggerWrite write;
  write.session = request.session;
  write.trigger = ui->second.trigger;
  dialog.title = tr("Save trigger");
  dialog.fileName = gt::triggerFileName(write.trigger.name);
  const auto chosen = platform_.askSavePath(dialog);
  if (!chosen) {
    triggerFailed(trf("Save dialog could not be shown: {}", chosen.error()));
    return;
  }
  if (!*chosen) return;
  write.file = (*chosen)->path;
  write.dialogAskedIfThere = (*chosen)->dialogAskedIfThere;
  if (gt::isInFolder(write.file, exampleFolder())) {
    triggerFailed(tr("Trigger was not saved: examples are not replaced, choose other folder"));
    return;
  }
  write.trigger.name = gt::nameForFile(write.trigger.name, write.file);
  writeOwnTrigger(write);
}

void GuiApp::drawTriggerListEntries(gui_session::SessionId id, const gt::TriggerListing& listing, int firstId) {
  const std::vector<std::string> names = gt::listedNames(listing.triggers);
  const SessionUi& ui = sessionUi_[id];
  for (std::size_t i = 0; i < names.size(); ++i) {
    const gt::ListedTrigger& entry = listing.triggers[i];
    ImGui::PushID(firstId + static_cast<int>(i));
    ImGui::BeginDisabled(!entry.problem.empty());
    const bool current = pathText(entry.file) == ui.triggerHome.path;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##trigger", current)) chooseTrigger(id, entry.file);
    ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), names[i].c_str());
    ImGui::EndDisabled();
    if (!entry.problem.empty()) tooltipAlways(entry.problem);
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

void GuiApp::drawTriggerNameRow(gui_session::SessionId id, SessionUi& ui) {
  constexpr int kExampleIds = 10'000;
  const ImGuiStyle& style = ImGui::GetStyle();
  const std::string save = withId(tr("Save"), "trigger_save");
  const std::string more = withId("...", "trigger_more");
  const float buttons = ImGui::CalcTextSize(tr("Save")).x + ImGui::CalcTextSize("...").x +
                        4 * style.FramePadding.x + 2 * style.ItemSpacing.x;
  std::string shown = shownTriggerName(ui.trigger);
  if (gt::hasUnsavedChanges(ui.trigger, ui.triggerHome)) shown += " *";
  ImGui::SetNextItemWidth((std::max)(ImGui::GetContentRegionAvail().x - buttons, ImGui::GetFontSize() * 4.0f));
  ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * kListWidthEm, 0), ImVec2(FLT_MAX, FLT_MAX));
  if (ImGui::BeginCombo("##name", shown.c_str(), ImGuiComboFlags_HeightLarge)) {
    if (ImGui::IsWindowAppearing()) readTriggerList();
    if (!triggerShelf_.read) {
      ImGui::TextDisabled("%s", tr("Reading..."));
    } else {
      if (triggerShelf_.own.triggers.empty()) ImGui::TextDisabled("%s", tr("No saved trigger"));
      drawTriggerListEntries(id, triggerShelf_.own, 0);
      if (!triggerShelf_.examples.triggers.empty()) {
        ImGui::SeparatorText(tr("Examples"));
        drawTriggerListEntries(id, triggerShelf_.examples, kExampleIds);
      }
    }
    ImGui::EndCombo();
  }
  if (!ui.triggerHome.path.empty()) tooltipAlways(ui.triggerHome.path);
  ImGui::SameLine();
  ImGui::BeginDisabled(ui.trigger.row.steps.empty());
  if (ImGui::Button(save.c_str())) saveTriggerOf(id, std::nullopt);
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button(more.c_str())) ImGui::OpenPopup("trigger_menu");
  if (!ImGui::BeginPopup("trigger_menu")) return;
  const bool empty = ui.trigger == TriggerFile{};
  if (ImGui::MenuItem(withId(tr("Save as..."), "save_as").c_str(), nullptr, false, !ui.trigger.row.steps.empty())) {
    askForFile({FileRequest::Kind::SaveTriggerAs, id});
  }
  if (ImGui::MenuItem(withId(tr("Rename..."), "rename").c_str(), nullptr, false, !empty)) {
    TriggerQuestion question{.kind = TriggerQuestion::Kind::Rename, .session = id};
    std::snprintf(question.text.data(), question.text.size(), "%s", ui.trigger.name.c_str());
    askAboutTrigger(std::move(question));
  }
  if (ImGui::MenuItem(withId(tr("Delete..."), "delete").c_str(), nullptr, false, !ui.triggerHome.path.empty())) {
    askAboutTrigger({.kind = TriggerQuestion::Kind::Delete, .session = id});
  }
  ImGui::Separator();
  if (ImGui::MenuItem(withId(tr("Open file..."), "open_file").c_str())) {
    askForFile({FileRequest::Kind::OpenTrigger, id});
  }
  if (ImGui::MenuItem(withId(tr("Open folder"), "open_folder").c_str())) openTriggerFolder();
  ImGui::Separator();
  if (ImGui::MenuItem(withId(tr("New trigger"), "new").c_str())) offerTrigger(id, {});
  ImGui::EndPopup();
}

void GuiApp::drawTriggerLines(SessionUi& ui, const std::vector<TriggerLane>& lanes) {
  TriggerViewState& state = ui.triggerView;
  const std::vector<trigger_row::Line>& lines = ui.trigger.row.lines;
  if (!ui.triggerHome.fromFile || lines.empty()) return;
  const bool missing = std::ranges::any_of(lines, [&lanes](const trigger_row::Line& line) {
    return line.deviceChannel >= lanes.size() || !lanes[line.deviceChannel].captured;
  });
  if (state.openLines) ImGui::SetNextItemOpen(*std::exchange(state.openLines, std::nullopt));
  if (missing && !state.linesMissing) ImGui::SetNextItemOpen(true);
  state.linesMissing = missing;
  if (!ImGui::CollapsingHeader(withId(tr("Lines"), "lines").c_str())) return;
  if (!state.linesNote.empty()) ImGui::TextWrapped("%s", state.linesNote.c_str());
  ImGui::BeginDisabled(runsOrRepeats(ui));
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
        drawChannelChoice(at, chip, lane.channel, lane.name, lane.color, darkInUse());
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if (!captured) {
      ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(darkInUse()));
      ImGui::TextWrapped("%s", trigger_row::notCapturedText(lines[i]).c_str());
      ImGui::PopStyleColor();
    }
    ImGui::PopID();
  }
  if (picked && gt::setLineChannel(ui.trigger, picked->first, picked->second)) {
    state.linesNote.clear();
    savePreferencesNow();
  }
  ImGui::EndDisabled();
}

const char* GuiApp::titleOf(TriggerQuestion::Kind kind) {
  using Kind = TriggerQuestion::Kind;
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

void GuiApp::drawTriggerQuestion(std::uint64_t number) {
  using Kind = TriggerQuestion::Kind;
  const auto asked = std::ranges::find(triggerQuestions_, number, &TriggerQuestion::number);
  TriggerQuestion& question = *asked;
  const Kind kind = question.kind;
  const SessionUi& ui = sessionUi_[question.session];
  const gui_session::Session* session = sessions_.find(question.session);
  const bool named = kind == Kind::SaveName || kind == Kind::Rename;
  bool entered = false;
  if (kind != Kind::Unsaved) drawSessionOfQuestion(question.session);
  switch (kind) {
  case Kind::Unsaved: {
    const std::string name = session != nullptr ? session->name : std::string();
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
                                 ui.triggerHome.path).c_str());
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
    TriggerQuestion answered = std::move(question);
    triggerQuestions_.erase(asked);
    if (accepted) {
      triggerAnswered(std::move(answered));
    } else if (dontSave && answered.next) {
      applyTrigger(answered.session, std::move(*answered.next));
    }
  }
}

void GuiApp::triggerAnswered(TriggerQuestion question) {
  using Kind = TriggerQuestion::Kind;
  const auto ui = sessionUi_.find(question.session);
  if (ui == sessionUi_.end()) return;
  switch (question.kind) {
  case Kind::Unsaved:
    saveTriggerOf(question.session, std::move(question.next));
    break;
  case Kind::SaveName: {
    if (triggerFolder().empty()) {
      triggerFailed(tr("Trigger was not saved: platform named no configuration directory"));
      break;
    }
    TriggerWrite write;
    write.session = question.session;
    write.trigger = ui->second.trigger;
    write.trigger.name = question.text.data();
    write.file = triggerFolder() / pathOf(gt::triggerFileName(write.trigger.name));
    write.next = std::move(question.next);
    writeOwnTrigger(write);
    break;
  }
  case Kind::Rename:
    renameTriggerOf(question.session, question.text.data());
    break;
  case Kind::Replace:
  case Kind::Changed:
    question.write.replace = true;
    writeOwnTrigger(question.write);
    break;
  case Kind::Delete:
    deleteTriggerOf(question.session);
    break;
  }
}

}
