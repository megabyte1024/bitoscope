/*
 * SPDX-License-Identifier: MIT
 */

#include "start_flow.h"

#include <utility>

namespace bitoscope::gui_capture {

void StartFlow::press(bool hasUnsavedCapture, UnsavedPolicy policy) {
  if (step_ != Step::Idle) return;
  told_.reset();
  message_.clear();
  step_ = hasUnsavedCapture && policy == UnsavedPolicy::Ask ? Step::AskUnsaved : Step::CheckMemory;
}

void StartFlow::answerUnsaved(UnsavedChoice choice, bool remember) {
  if (step_ == Step::SaveFirst && choice == UnsavedChoice::Cancel) step_ = Step::Idle;
  if (step_ != Step::AskUnsaved) return;
  saveFailed_ = false;
  switch (choice) {
    case UnsavedChoice::Cancel:
      step_ = Step::Idle;
      return;
    case UnsavedChoice::DontSave:
      if (remember) remembered_ = UnsavedPolicy::DontSave;
      step_ = Step::CheckMemory;
      return;
    case UnsavedChoice::Save:
      saveAll_ = {};
      step_ = Step::SaveFirst;
      return;
  }
}

bool StartFlow::saveNext(std::size_t unsaved, bool saving) {
  if (step_ != Step::SaveFirst) return false;
  const SaveAll::Step next = saveAll_.next(unsaved, saving);
  saveFailed_ = next == SaveAll::Step::Failed;
  if (next == SaveAll::Step::Done) step_ = Step::CheckMemory;
  if (saveFailed_) step_ = Step::AskUnsaved;
  return next == SaveAll::Step::SaveNext;
}

void StartFlow::memoryChecked(const std::expected<bitoscope::acquisition::MemoryCheck, std::string>& check,
                              std::size_t letGo, StillHolding holding) {
  if (step_ != Step::CheckMemory) return;
  const bool enoughAsItIs =
      check.has_value() && check->answer == bitoscope::acquisition::MemoryCheck::Answer::Fits && letGo == 0;
  if (!enoughAsItIs && !holding.empty()) {
    waitForRoom(std::move(holding), Step::CheckMemory);
    return;
  }
  if (!check.has_value()) {
    message_ = check.error();
    step_ = Step::ShowRefusal;
    return;
  }
  told_ = *check;
  if (check->answer == bitoscope::acquisition::MemoryCheck::Answer::Warn) {
    message_ = check->text;
    step_ = Step::AskStartAnyway;
    return;
  }
  step_ = Step::Start;
}

void StartFlow::memoryCheckedAgain(const std::expected<bitoscope::acquisition::MemoryCheck, std::string>& now) {
  if (step_ != Step::Launch || (now && told_ && holdsAsMuch(*now, *told_))) return;
  told_.reset();
  memory_.reset();
  step_ = Step::CheckMemory;
}

std::optional<bitoscope::acquisition::MemoryPromise> StartFlow::promised() const {
  return told_ ? std::optional(told_->promise) : std::nullopt;
}

void StartFlow::answerStartAnyway(bool start) {
  if (step_ != Step::AskStartAnyway) return;
  step_ = start ? Step::Start : Step::Idle;
}

void StartFlow::roomMade(StillHolding holding) {
  if (step_ != Step::Start) return;
  if (holding.empty()) {
    step_ = Step::Launch;
  } else {
    waitForRoom(std::move(holding), Step::Launch);
  }
}

bool StartFlow::runEnded(uint64_t run) {
  if (step_ != Step::WaitForRoom || std::erase(holding_.runs, run) == 0) return false;
  return goOnOnceRoomIsBack();
}

bool StartFlow::freed(uint64_t number) {
  if (step_ != Step::WaitForRoom || !holding_.frees || number < *holding_.frees) return false;
  holding_.frees.reset();
  return goOnOnceRoomIsBack();
}

bool StartFlow::searchReleased(uint64_t search) {
  if (step_ != Step::WaitForRoom || std::erase(holding_.searches, search) == 0) return false;
  return goOnOnceRoomIsBack();
}

bool StartFlow::goOnOnceRoomIsBack() {
  if (!holding_.empty()) return false;
  step_ = afterRoom_;
  return true;
}

void StartFlow::waitForRoom(StillHolding holding, Step then) {
  holding_ = std::move(holding);
  afterRoom_ = then;
  step_ = Step::WaitForRoom;
}

void StartFlow::dismiss() {
  if (step_ == Step::ShowRefusal) step_ = Step::Idle;
}

void StartFlow::reset() {
  step_ = Step::Idle;
  holding_ = {};
  told_.reset();
  message_.clear();
  memory_.reset();
}

std::optional<UnsavedPolicy> StartFlow::takeRememberedPolicy() { return std::exchange(remembered_, std::nullopt); }

}
