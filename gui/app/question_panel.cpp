/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <numbers_as_text.h>
#include <popup.h>
#include <question_queue.h>
#include <whole_file.h>

#include "path_text.h"
#include "theme.h"
#include "tr.h"

namespace bitoscope::gui {

namespace {

namespace gc = gui_capture;

constexpr float kQuestionWidthEm = 28.0f;
constexpr float kFileListHeightEm = 24.0f;
constexpr std::size_t kLinesOfSessionsAtMost = 8;

void tooltipAnyway(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", text);
  }
}

bool pressed(ImGuiKey key) {
  constexpr bool repeat = false;
  return ImGui::IsKeyPressed(key, repeat);
}

bool button(const char* label, const char* id) { return ImGui::Button(withId(label, id).c_str()); }

bool okPressed() {
  return gui_popup::rightAlignedButton(tr("OK")) || pressed(ImGuiKey_Escape) || pressed(ImGuiKey_Enter);
}

void disabledText(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

void wrappedBullet(const std::string& text) {
  ImGui::Bullet();
  ImGui::TextWrapped("%s", text.c_str());
}

void notSavedText(std::size_t captures, const std::string& session) {
  ImGui::TextWrapped("%s", trfn("{} capture in {} is not saved.", "{} captures in {} are not saved.", captures,
                                display_text::withThousands(captures), session)
                             .c_str());
}

std::size_t thingsNotSaved(const std::vector<gc::ClosingPanel>& panels) {
  std::size_t things = 0;
  for (const gc::ClosingPanel& panel : panels) things += gc::notSaved(panel);
  return things;
}

void notSavedList(const std::vector<gc::ClosingPanel>& asked) {
  std::size_t captures = 0;
  for (const gc::ClosingPanel& panel : asked) captures += panel.unsaved;
  const std::size_t things = thingsNotSaved(asked);
  if (asked.size() == 1) {
    if (captures != 0) {
      notSavedText(captures, asked.front().name);
    }
    if (asked.front().trigger) {
      const std::string& trigger = *asked.front().trigger;
      ImGui::TextWrapped("%s", trigger.empty() ? tr("Trigger is not saved.")
                                               : trf("Trigger '{}' has changes that are not saved.", trigger).c_str());
    }
  } else {
    ImGui::TextWrapped("%s", (things == captures
                                ? trf("{} captures in {} sessions are not saved:", display_text::withThousands(captures),
                                      asked.size())
                                : trf("Captures and changes of triggers in {} sessions are not saved:", asked.size()))
                               .c_str());
    const float lines = static_cast<float>((std::min)(things, kLinesOfSessionsAtMost));
    if (ImGui::BeginChild("sessions", ImVec2(0.0f, lines * ImGui::GetTextLineHeightWithSpacing()))) {
      for (const gc::ClosingPanel& panel : asked) {
        if (panel.unsaved != 0) {
          wrappedBullet(trfn("{}: {} capture", "{}: {} captures", panel.unsaved, panel.name,
                             display_text::withThousands(panel.unsaved)));
        }
        if (panel.trigger) {
          wrappedBullet(panel.trigger->empty() ? trf("{}: trigger", panel.name)
                                               : trf("{}: trigger '{}'", panel.name, *panel.trigger));
        }
      }
    }
    ImGui::EndChild();
  }
}

struct SaveQuestion {
  std::size_t notSaved = 0;
  bool saving = false;
  std::string blocked;
  const char* saveTip = nullptr;
  const char* cancelTip = nullptr;
};

std::optional<gc::UnsavedChoice> saveButtons(const SaveQuestion& question) {
  if (question.saving) {
    ImGui::TextUnformatted(tr("Saving..."));
  }
  ImGui::Separator();
  std::optional<gc::UnsavedChoice> choice;
  ImGui::BeginDisabled(question.saving || !question.blocked.empty());
  if (button(question.notSaved == 1 ? tr("Save") : tr("Save all"), "save")) {
    choice = gc::UnsavedChoice::Save;
  }
  ImGui::EndDisabled();
  if (!question.blocked.empty()) {
    tooltipAnyway(question.blocked.c_str());
  } else if (question.notSaved == 1) {
    tooltipAnyway(question.saveTip);
  } else {
    tooltipAnyway(tr("What has file is saved there. Several captures of one session without file get one name and "
                     "numbers."));
  }
  ImGui::SameLine();
  ImGui::BeginDisabled(question.saving);
  if (button(tr("Don't save"), "dont_save")) {
    choice = gc::UnsavedChoice::DontSave;
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (button(tr("Cancel"), "cancel") || pressed(ImGuiKey_Escape)) {
    choice = gc::UnsavedChoice::Cancel;
  }
  if (question.cancelTip != nullptr) {
    tooltipAnyway(question.cancelTip);
  }
  return choice;
}

}

std::uint64_t GuiApp::tell(std::string text) { return tell(tr("File"), std::move(text)); }

std::uint64_t GuiApp::tell(std::string title, std::string text) {
  const auto waiting = std::ranges::find_if(
      messages_, [&](const Message& message) { return message.title == title && message.text == text; });
  if (waiting != messages_.end()) return waiting->number;
  messages_.push_back({++questionsAsked_, std::move(title), std::move(text)});
  return questionsAsked_;
}

void GuiApp::drawQuestions() {
  std::vector<gui_popup::Question> wanted;
  const auto ask = [&wanted](std::string key, const std::string& title, std::function<void()> content,
                             bool givesWay = false) {
    wanted.push_back({std::move(key), givesWay, [title, content = std::move(content)] {
      gui_popup::questionBox(title.c_str(), ImGui::GetFontSize() * kQuestionWidthEm, content);
    }});
  };
  if (closeFlow_.offersToLeaveWithoutWaiting() && !tellsSettingsNotStored()) {
    ask("close/waiting", withId(tr("Still saving"), "close/waiting"), [this] { drawLeaveWithoutWaitingQuestion(); });
  }
  if (!closeFlow_.ending()) {
    using Step = gc::StartFlow::Step;
    for (const gui_session::Session& session : sessions_.sessions()) {
      const auto found = sessionUi_.find(session.id);
      if (found == sessionUi_.end()) {
        continue;
      }
      const gui_session::SessionId id = session.id;
      SessionUi& ui = found->second;
      const Step step = ui.startFlow.step();
      if (step == Step::AskUnsaved || step == Step::SaveFirst) {
        ask(std::format("start/{}/unsaved", id), withId(tr("Save unsaved changes?"), "start/unsaved"),
            [this, id, &ui] { drawUnsavedQuestion(id, ui); }, step == Step::SaveFirst);
      }
      if (step == Step::AskStartAnyway) {
        ask(std::format("start/{}/anyway", id), withId(tr("Start anyway?"), "start/anyway"),
            [this, id, &ui] { drawStartAnywayQuestion(id, ui); });
      }
      if (step == Step::ShowRefusal) {
        ask(std::format("start/{}/refusal", id), withId(tr("Not enough memory"), "start/refusal"),
            [this, id, &ui] { drawStartRefusal(id, ui); });
      }
      if (ui.startProblem) {
        ask(std::format("start/{}/problem", id), withId(tr("Cannot start capture"), "start/problem"),
            [this, id, &ui] { drawStartProblem(id, ui); });
      }
    }
    if (!closeFlow_.question().empty()) {
      ask("close", withId(tr("Save unsaved changes?"), "close/unsaved"), [this] { drawCloseQuestion(); },
          closeFlow_.saves());
    }
    for (const ReplaceQuestion& question : replaceQuestions_) {
      const char* const title = question.reason == ReplaceReason::ChangedMeanwhile ? tr("File changed") : tr("Replace");
      ask(std::format("replace/{}", question.number), withId(title, "file/replace"),
          [this, number = question.number] { drawReplaceQuestion(number); });
    }
    std::erase_if(triggerQuestions_, [this](const TriggerQuestion& question) { return !sessionUi_.contains(question.session); });
    for (const TriggerQuestion& question : triggerQuestions_) {
      ask(std::format("trigger/{}", question.number), withId(titleOf(question.kind), "trigger/question"),
          [this, number = question.number] { drawTriggerQuestion(number); });
    }
    if (filesNotOpened_.windowWanted() && !restoreRunning_) {
      ask("files_not_opened", withId(tr("Files not opened"), "files_not_opened"), [this] { drawFilesNotOpened(); });
    }
    for (const Message& message : messages_) {
      ask(std::format("message/{}", message.number), withId(message.title.c_str(), "file/error"),
          [this, number = message.number] { drawMessage(number); });
    }
  }
  questions_.draw(wanted);
}

void GuiApp::drawMessage(std::uint64_t number) {
  const auto message = std::ranges::find(messages_, number, &Message::number);
  ImGui::TextWrapped("%s", message->text.c_str());
  ImGui::Separator();
  if (okPressed()) {
    messages_.erase(message);
  }
}

void GuiApp::drawFilesNotOpened() {
  ImGui::TextWrapped("%s", tr("These files were open last time and could not be opened now. They are tried again at next "
                              "start."));
  std::optional<std::string> tried;
  std::optional<std::string> removed;
  const float highest = ImGui::GetFontSize() * kFileListHeightEm;
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, highest));
  if (ImGui::BeginChild("files", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize)) {
    for (const gui_prefs::FileNotOpened& file : filesNotOpened_.files()) {
      ImGui::PushID(file.path.c_str());
      ImGui::Separator();
      ImGui::TextWrapped("%s", file.path.c_str());
      disabledText(file.tryingAgain ? std::string(tr("Opening...")) : file.reason);
      ImGui::BeginDisabled(file.tryingAgain);
      if (button(tr("Try again"), "try_again")) tried = file.path;
      ImGui::SameLine();
      if (button(tr("Remove from list"), "remove")) removed = file.path;
      tooltipAnyway(tr("File stays on disk, but is not opened at next start."));
      ImGui::EndDisabled();
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::Separator();
  if (okPressed()) filesNotOpened_.windowClosed();
  if (tried) {
    filesNotOpened_.tryAgain(*tried);
    openFile(display_text::pathOf(*tried), OpenedBy::TriedAgain);
  }
  if (removed) {
    filesNotOpened_.dropped(*removed);
    logger_.logf(log::LogLevel::info, "file", "Previous session file {} removed from list", *removed);
    savePreferencesNow();
  }
}

void GuiApp::drawReplaceQuestion(std::uint64_t number) {
  const auto asked = std::ranges::find(replaceQuestions_, number, &ReplaceQuestion::number);
  switch (asked->reason) {
  case ReplaceReason::FileExists:
  case ReplaceReason::HoldsOtherCapture:
    ImGui::TextWrapped("%s", trf("Replace {}?", display_text::pathText(asked->path.filename())).c_str());
    if (asked->reason == ReplaceReason::HoldsOtherCapture) {
      ImGui::TextWrapped("%s", tr("File holds other capture now, not this one."));
    }
    break;
  case ReplaceReason::ChangedMeanwhile:
    ImGui::TextWrapped("%s", tr("File was changed meanwhile: replace it?"));
    ImGui::TextWrapped("%s", display_text::pathText(asked->path).c_str());
    break;
  }
  ImGui::Separator();
  const bool replace = ImGui::Button(tr("Replace"));
  ImGui::SameLine();
  const bool cancel = ImGui::Button(tr("Cancel")) || pressed(ImGuiKey_Escape);
  if (!replace && !cancel) {
    return;
  }
  const ReplaceQuestion question = std::move(*asked);
  replaceQuestions_.erase(asked);
  if (!replace) {
    const gui_session::Session* session = sessions_.find(question.session);
    logger_.logf(log::LogLevel::info, "file", "{}: Save cancelled; {} is not replaced",
                 session != nullptr ? session->name : std::to_string(question.session),
                 display_text::pathText(question.path));
  }
  question.answered(replace);
}

void GuiApp::startAnswered(gui_session::SessionId id, SessionUi& ui) {
  using Step = gc::StartFlow::Step;
  if (ui.startFlow.step() == Step::CheckMemory || ui.startFlow.step() == Step::Start) {
    advanceStartFlow(id, ui);
  }
}

void GuiApp::drawSessionOfQuestion(gui_session::SessionId id) const {
  if (sessions_.sessions().size() > 1) {
    disabledText(sessions_.find(id)->name);
  }
}

void GuiApp::drawUnsavedQuestion(gui_session::SessionId id, SessionUi& ui) {
  const std::size_t captures = unsavedCount(ui);
  notSavedText(captures, sessions_.find(id)->name);
  ImGui::TextWrapped("%s", trfn("New capture replaces it.", "New capture replaces them.", captures).c_str());
  SaveQuestion question;
  question.notSaved = captures;
  question.saving = ui.startFlow.step() == gc::StartFlow::Step::SaveFirst;
  if (const auto blocked = question.saving ? std::nullopt : saveBlockedOf(ui)) {
    question.blocked = saveBlockedText(*blocked);
  }
  question.saveTip = tr("Save capture, then start new one");
  ImGui::BeginDisabled(question.saving);
  ImGui::Checkbox(tr("Remember my choice and do not ask again"), &ui.rememberUnsavedChoice);
  ImGui::EndDisabled();
  if (ui.startFlow.saveFailed()) {
    const auto error = gc::lastSaveError(ui.history, ui.capture);
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(darkInUse()));
    ImGui::TextWrapped("%s", error ? trf("Not saved: {}", *error).c_str() : tr("Save was cancelled: capture was not started."));
    ImGui::PopStyleColor();
  }
  if (const auto choice = saveButtons(question)) {
    ui.startFlow.answerUnsaved(*choice, ui.rememberUnsavedChoice);
    endSaveAll(id, ui);
    startAnswered(id, ui);
  }
}

void GuiApp::drawStartAnywayQuestion(gui_session::SessionId id, SessionUi& ui) {
  drawSessionOfQuestion(id);
  ImGui::TextWrapped("%s", tr("Probably not enough memory for whole capture."));
  if (const auto floor = ui.startFlow.floor(); floor && ui.startRequest) {
    const std::string samples = display_text::withThousands(*floor);
    const std::string duration = durationText(*floor, ui.startRequest->request.sample_rate_milli_hz);
    ImGui::TextWrapped("%s", (ui.startRequest->request.trigger
                                ? trf("All pre-trigger samples and at least {} samples after trigger ({}) fit "
                                      "even if nothing compresses; usually more fit.",
                                      samples, duration)
                                : trf("At least {} samples ({}) fit even if nothing compresses, unless memory is "
                                      "taken meanwhile; usually more fit.",
                                      samples, duration))
                               .c_str());
  }
  disabledText(ui.startFlow.message());
  ImGui::Separator();
  if (ImGui::Button(tr("Start anyway"))) {
    ui.startFlow.answerStartAnyway(true);
  }
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel")) || pressed(ImGuiKey_Escape)) {
    ui.startFlow.answerStartAnyway(false);
  }
  startAnswered(id, ui);
}

void GuiApp::drawStartRefusal(gui_session::SessionId id, SessionUi& ui) {
  drawSessionOfQuestion(id);
  ImGui::TextWrapped("%s", tr("Not even smallest part of this capture fits in memory free now, so nothing "
                              "was started."));
  disabledText(ui.startFlow.message());
  ImGui::TextUnformatted(tr("What would work:"));
  if (ui.alternatives && ui.alternatives->channels) {
    wrappedBullet(trfn("At most {} channel", "At most {} channels", *ui.alternatives->channels,
                       *ui.alternatives->channels));
  }
  if (ui.alternatives && ui.alternatives->rateMilliHz) {
    wrappedBullet(trf("Sample rate of {} or lower", display_text::formatFrequency(*ui.alternatives->rateMilliHz)));
  }
  if (ui.alternatives && ui.alternatives->lengthSamples) {
    wrappedBullet(trf("Length of {} samples or fewer", display_text::withThousands(*ui.alternatives->lengthSamples)));
  }
  wrappedBullet(tr("More free memory: close other programs or other sessions' captures"));
  ImGui::Separator();
  if (okPressed()) {
    ui.startFlow.dismiss();
  }
}

void GuiApp::drawStartProblem(gui_session::SessionId id, SessionUi& ui) {
  drawSessionOfQuestion(id);
  ImGui::TextWrapped("%s", ui.startProblem->c_str());
  ImGui::Separator();
  if (okPressed()) {
    ui.startProblem.reset();
  }
}

std::string GuiApp::closeSaveBlockedText() const {
  const std::vector<gc::ClosingPanel>& asked = closeFlow_.question();
  for (const gc::ClosingPanel& panel : asked) {
    const auto ui = sessionUi_.find(panel.id);
    const auto blocked = ui != sessionUi_.end() && panel.unsaved != 0 ? saveBlockedOf(ui->second) : std::nullopt;
    if (blocked) {
      return asked.size() == 1 ? saveBlockedText(*blocked) : std::format("{}: {}", panel.name, saveBlockedText(*blocked));
    }
  }
  return {};
}

void GuiApp::drawCloseQuestion() {
  const std::vector<gc::ClosingPanel>& asked = closeFlow_.question();
  const bool app = closeFlow_.closingApp();
  notSavedList(asked);
  ImGui::TextWrapped("%s", app ? tr("What is not saved is lost when bitoscope closes.")
                               : tr("What is not saved is lost when panel closes."));
  SaveQuestion question;
  question.notSaved = thingsNotSaved(asked);
  question.saving = closeFlow_.saves();
  question.blocked = question.saving ? std::string() : closeSaveBlockedText();
  question.saveTip = app ? tr("Save, then go on closing") : tr("Save, then close panel");
  question.cancelTip = app ? tr("Keep bitoscope open") : nullptr;
  if (const auto choice = saveButtons(question)) {
    closeFlow_.answer(*choice);
    advanceCloseFlow();
  }
}

void GuiApp::drawLeaveWithoutWaitingQuestion() {
  std::string names;
  ImGui::TextWrapped("%s", tr("bitoscope closes by itself when these files are written:"));
  for (const gc::StillGoing& one : stillGoing()) {
    if (one.kind != gc::StillGoing::Kind::File) continue;
    wrappedBullet(one.name);
    names += std::format("{}{}", names.empty() ? "" : ", ", one.name);
  }
  ImGui::TextWrapped("%s", tr("If you close without waiting, they may be missing or incomplete."));
  if (const std::vector<gc::ClosingPanel> lost = closeFlow_.notSavedYet(closingPanels()); !lost.empty()) {
    ImGui::Separator();
    notSavedList(lost);
    ImGui::TextWrapped("%s", tr("What is not saved is lost when bitoscope closes."));
  }
  ImGui::Separator();
  if (ImGui::Button(tr("Close without waiting"))) {
    logger_.logf(log::LogLevel::warning, "gui", "Closing without waiting for: {}", names);
    fileWorker_->giveUpWrites();
    settingsGivenUp_ = storesAnswered_ != storesAsked_;
    closeFlow_.leaveWithoutWaiting();
    advanceCloseFlow();
    return;
  }
  if (!closeFlow_.canBeCalledOff()) return;
  ImGui::SameLine();
  const bool cancel = ImGui::Button(tr("Cancel")) || pressed(ImGuiKey_Escape);
  tooltipAnyway(tr("Keep bitoscope open"));
  if (cancel) {
    closeFlow_.callOff();
    advanceCloseFlow();
  }
}

}
