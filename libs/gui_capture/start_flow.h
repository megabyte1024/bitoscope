/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "acquisition.h"
#include "memory_ledger.h"
#include "save_all.h"
#include "start_memory.h"
#include "unsaved_policy.h"

namespace bitoscope::gui_capture {

class StartFlow {
 public:
  enum class Step {
    Idle,
    AskUnsaved,
    SaveFirst,
    CheckMemory,
    WaitForRoom,
    AskStartAnyway,
    ShowRefusal,
    Start,
    Launch,
  };

  Step step() const { return step_; }

  void press(bool hasUnsavedCapture, UnsavedPolicy policy);

  void answerUnsaved(UnsavedChoice choice, bool remember);
  bool saveNext(std::size_t unsaved, bool saving);
  bool saveFailed() const { return saveFailed_; }

  void memoryChecked(const std::expected<bitoscope::acquisition::MemoryCheck, std::string>& check, std::size_t letGo = 0,
                     StillHolding holding = {});
  void memoryChecked(const RoomPlan& plan) { memoryChecked(plan.check, plan.letGo, plan.holding); }

  void memoryCheckedAgain(const std::expected<bitoscope::acquisition::MemoryCheck, std::string>& now);
  std::optional<bitoscope::acquisition::MemoryPromise> promised() const;

  void answerStartAnyway(bool start);

  void roomMade(StillHolding holding);

  bool runEnded(uint64_t run);

  bool freed(uint64_t number);

  bool searchReleased(uint64_t search);

  void holdMemory(std::shared_ptr<bitoscope::capture::CaptureMemory> memory) { memory_ = std::move(memory); }
  const std::shared_ptr<bitoscope::capture::CaptureMemory>& memory() const { return memory_; }
  std::shared_ptr<bitoscope::capture::CaptureMemory> takeMemory() { return std::exchange(memory_, nullptr); }

  void dismiss();

  void reset();

  std::optional<uint64_t> floor() const { return told_ ? told_->floor_samples : std::nullopt; }
  const std::string& message() const { return message_; }

  std::optional<UnsavedPolicy> takeRememberedPolicy();

 private:
  void waitForRoom(StillHolding holding, Step then);
  bool goOnOnceRoomIsBack();

  Step step_ = Step::Idle;
  SaveAll saveAll_;
  bool saveFailed_ = false;
  StillHolding holding_;
  Step afterRoom_ = Step::Idle;
  std::optional<bitoscope::acquisition::MemoryCheck> told_;
  std::string message_;
  std::optional<UnsavedPolicy> remembered_;
  std::shared_ptr<bitoscope::capture::CaptureMemory> memory_;
};

}
