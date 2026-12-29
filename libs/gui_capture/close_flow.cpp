/*
 * SPDX-License-Identifier: MIT
 */

#include "close_flow.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace bitoscope::gui_capture {

namespace {

const ClosingPanel* findPanel(const std::vector<ClosingPanel>& panels, uint64_t id) {
  for (const ClosingPanel& panel : panels) {
    if (panel.id == id) return &panel;
  }
  return nullptr;
}

bool isUnwritten(const StillGoing& one) {
  return one.kind == StillGoing::Kind::File || one.kind == StillGoing::Kind::Settings;
}

}

std::size_t notSaved(const ClosingPanel& panel) { return panel.unsaved + (panel.trigger ? 1 : 0); }

bool CloseFlow::requestPanelClose(uint64_t panel, UnsavedPolicy remembered) {
  if (active()) return false;
  finish(Action{});
  scope_ = Scope::Panel;
  panel_ = panel;
  remembered_ = remembered;
  return true;
}

bool CloseFlow::requestAppClose(UnsavedPolicy remembered) {
  if (scope_ == Scope::App) return true;
  const bool waitsForAnswer = !question_.empty() && !saves_;
  if (scope_ == Scope::Panel && waitsForAnswer) return false;
  finish(Action{});
  scope_ = Scope::App;
  remembered_ = remembered;
  return true;
}

void CloseFlow::answer(UnsavedChoice choice) {
  if (question_.empty()) return;
  if (choice == UnsavedChoice::Cancel) cancelled_ = true;
  if (saves_) return;
  saves_ = choice == UnsavedChoice::Save;
  dontSave_ = choice == UnsavedChoice::DontSave;
}

CloseFlow::Action CloseFlow::finish(Action action) {
  scope_ = Scope::None;
  panel_ = 0;
  question_.clear();
  saves_ = false;
  dontSave_ = false;
  cancelled_ = false;
  savesPanel_.reset();
  saveAll_ = {};
  answered_.clear();
  leavingSince_.reset();
  endingSince_.reset();
  endedNowSince_.reset();
  forced_ = false;
  filesWaitedFor_.clear();
  offersToLeaveWithoutWaiting_ = false;
  leavesWithoutWaiting_ = false;
  shownWait_.reset();
  return action;
}

void CloseFlow::requestAppEnd() {
  if (ending()) return;
  const std::optional<uint64_t> since = leavingSince_;
  const bool withoutWaiting = leavesWithoutWaiting_;
  finish(Action{});
  scope_ = Scope::App;
  remembered_ = UnsavedPolicy::DontSave;
  leavingSince_ = since;
  leavesWithoutWaiting_ = withoutWaiting;
  forced_ = true;
}

void CloseFlow::leaveWithoutWaiting() {
  if (!offersToLeaveWithoutWaiting_) return;
  leavesWithoutWaiting_ = true;
  question_.clear();
}

void CloseFlow::callOff() {
  if (canBeCalledOff()) cancelled_ = true;
}

void CloseFlow::timeWaitForFiles(const Action& action, const std::vector<StillGoing>& going, uint64_t nowMs) {
  std::vector<StillGoing> files;
  std::ranges::copy_if(going, std::back_inserter(files), isUnwritten);
  const bool waits = action.kind == Action::Kind::Wait || action.kind == Action::Kind::EndNow;
  if (scope_ != Scope::App || !waits ||
      std::ranges::contains(going, StillGoing::Kind::Firmware, &StillGoing::kind)) {
    files.clear();
  }
  if (files != filesWaitedFor_) {
    filesWaitedFor_ = std::move(files);
    filesWaitedForSince_ = nowMs;
  }
  offersToLeaveWithoutWaiting_ =
      !filesWaitedFor_.empty() && nowMs - filesWaitedForSince_ >= kLeavingWithoutWaitingIsOfferedAfterMs;
}

CloseFlow::Action CloseFlow::leave(const std::vector<StillGoing>& going, uint64_t nowMs) {
  using Kind = StillGoing::Kind;
  if (!leavingSince_) leavingSince_ = nowMs;
  const auto first = std::ranges::find_if(going, [this](const StillGoing& one) {
    return ending() || isUnwritten(one) || one.kind == Kind::Firmware;
  });
  if (!ending() && first == going.end()) {
    endingSince_ = nowMs;
    return Action{Action::Kind::EndPrograms, 0};
  }
  if (first == going.end()) return finish(Action{Action::Kind::CloseApp, 0});
  const auto isProgram = [](const StillGoing& one) { return one.kind == Kind::Device || one.kind == Kind::Decoders; };
  if (ending() && !endedNowSince_ && std::ranges::any_of(going, isProgram) &&
      nowMs - *endingSince_ >= kClosingAnswerLimitMs) {
    endedNowSince_ = nowMs;
    return Action{Action::Kind::EndNow, 0};
  }
  if (endedNowSince_ && std::ranges::all_of(going, isProgram) && nowMs - *endedNowSince_ >= kClosingLeaveLimitMs) {
    return finish(Action{Action::Kind::CloseApp, 0});
  }
  if (nowMs - *leavingSince_ >= kClosingIsShownAfterMs) shownWait_ = *first;
  return Action{Action::Kind::Wait, 0};
}

CloseFlow::Action CloseFlow::waitForSave(const std::vector<StillGoing>& going, uint64_t nowMs) {
  const auto file = std::ranges::find(going, StillGoing::Kind::File, &StillGoing::kind);
  if (scope_ == Scope::App && file != going.end()) return leave({*file}, nowMs);
  return Action{Action::Kind::Wait, 0};
}

std::vector<ClosingPanel> CloseFlow::toAskAbout(const std::vector<ClosingPanel>& panels) const {
  std::vector<ClosingPanel> open;
  if (forced_) return open;
  for (ClosingPanel panel : panels) {
    if (!closes(panel) || answered_.contains(panel.id)) continue;
    if (remembered_ != UnsavedPolicy::Ask) panel.unsaved = 0;
    if (scope_ == Scope::App && panel.triggerComesBack) panel.trigger.reset();
    if (notSaved(panel) != 0) open.push_back(std::move(panel));
  }
  return open;
}

CloseFlow::Action CloseFlow::next(const std::vector<ClosingPanel>& panels, const std::vector<StillGoing>& going,
                                  uint64_t nowMs) {
  const Action action = decide(panels, going, nowMs);
  timeWaitForFiles(action, going, nowMs);
  return action;
}

CloseFlow::Action CloseFlow::decide(const std::vector<ClosingPanel>& panels, const std::vector<StillGoing>& going,
                                    uint64_t nowMs) {
  if (scope_ == Scope::None) return Action{};
  if (ending() || leavesWithoutWaiting_) return leave(going, nowMs);
  if (cancelled_) return finish(Action{Action::Kind::Abort, 0});
  if (scope_ == Scope::Panel) {
    const ClosingPanel* panel = findPanel(panels, panel_);
    if (panel == nullptr) return finish(Action{});
    if (panel->running) return finish(Action{Action::Kind::Abort, 0});
  }

  const auto settings = std::ranges::find(going, StillGoing::Kind::Settings, &StillGoing::kind);
  if (scope_ == Scope::App && !forced_ && question_.empty() && settings != going.end()) return leave({*settings}, nowMs);

  std::vector<ClosingPanel> open = toAskAbout(panels);
  if (std::exchange(dontSave_, false)) {
    for (const ClosingPanel& panel : open) answered_.insert(panel.id);
    open.clear();
  }
  if (question_.empty() || open.empty()) {
    question_.clear();
    const bool saving = std::ranges::any_of(panels, [this](const ClosingPanel& panel) {
      return closes(panel) && panel.saving && !answered_.contains(panel.id) && (!panel.running || panel.unsaved != 0);
    });
    if (saving) return waitForSave(going, nowMs);
  }
  question_ = std::move(open);
  if (question_.empty()) {
    return scope_ == Scope::Panel ? finish(Action{Action::Kind::ClosePanel, panel_}) : leave(going, nowMs);
  }
  leavingSince_.reset();
  shownWait_.reset();
  if (!saves_) return Action{Action::Kind::Ask, 0};

  const ClosingPanel* panel = savesPanel_ ? findPanel(question_, *savesPanel_) : nullptr;
  if (panel == nullptr) {
    panel = &question_.front();
    savesPanel_ = panel->id;
    saveAll_ = {};
  }
  switch (saveAll_.next(notSaved(*panel), panel->saving)) {
    case SaveAll::Step::Wait:
      return Action{Action::Kind::Wait, 0};
    case SaveAll::Step::Failed:
      return finish(Action{Action::Kind::Abort, 0});
    case SaveAll::Step::SaveNext:
    case SaveAll::Step::Done:
      break;
  }
  return Action{panel->unsaved != 0 ? Action::Kind::StartSave : Action::Kind::SaveTrigger, panel->id};
}

}
