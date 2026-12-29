/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "save_all.h"
#include "unsaved_policy.h"

namespace bitoscope::gui_capture {

struct ClosingPanel {
  uint64_t id = 0;
  std::string name;
  std::size_t unsaved = 0;
  bool saving = false;
  bool running = false;
  std::optional<std::string> trigger{};
  bool triggerComesBack = false;
};

std::size_t notSaved(const ClosingPanel& panel);

struct StillGoing {
  enum class Kind { File, Settings, Firmware, Device, Decoders };
  Kind kind = Kind::File;
  std::string name;
  bool operator==(const StillGoing&) const = default;
};

inline constexpr uint64_t kClosingIsShownAfterMs = 300;
inline constexpr uint64_t kClosingAnswerLimitMs = 5000;
inline constexpr uint64_t kClosingLeaveLimitMs = 5000;
inline constexpr uint64_t kLeavingWithoutWaitingIsOfferedAfterMs = 10'000;

class CloseFlow {
 public:
  struct Action {
    enum class Kind {
      None,
      Ask,
      StartSave,
      SaveTrigger,
      Wait,
      ClosePanel,
      EndPrograms,
      EndNow,
      CloseApp,
      Abort,
    };
    Kind kind = Kind::None;
    uint64_t panel = 0;
    bool operator==(const Action&) const = default;
  };

  bool requestPanelClose(uint64_t panel, UnsavedPolicy remembered = UnsavedPolicy::Ask);
  bool requestAppClose(UnsavedPolicy remembered = UnsavedPolicy::Ask);

  void requestAppEnd();

  void answer(UnsavedChoice choice);

  void leaveWithoutWaiting();

  bool canBeCalledOff() const { return active() && !ending() && !forced_; }
  void callOff();

  Action next(const std::vector<ClosingPanel>& panels, const std::vector<StillGoing>& going = {}, uint64_t nowMs = 0);

  std::vector<ClosingPanel> notSavedYet(const std::vector<ClosingPanel>& panels) const { return toAskAbout(panels); }

  bool active() const { return scope_ != Scope::None; }
  bool closingApp() const { return scope_ == Scope::App; }
  const std::vector<ClosingPanel>& question() const { return question_; }
  bool saves() const { return saves_; }
  bool leaving() const { return leavingSince_.has_value(); }
  bool ending() const { return endingSince_.has_value(); }
  bool forced() const { return forced_; }
  const std::optional<StillGoing>& shownWait() const { return shownWait_; }
  bool leavesWithoutWaiting() const { return leavesWithoutWaiting_; }
  bool offersToLeaveWithoutWaiting() const { return offersToLeaveWithoutWaiting_; }

 private:
  enum class Scope { None, Panel, App };
  Action finish(Action action);
  Action decide(const std::vector<ClosingPanel>& panels, const std::vector<StillGoing>& going, uint64_t nowMs);
  Action leave(const std::vector<StillGoing>& going, uint64_t nowMs);
  void timeWaitForFiles(const Action& action, const std::vector<StillGoing>& going, uint64_t nowMs);
  Action waitForSave(const std::vector<StillGoing>& going, uint64_t nowMs);
  std::vector<ClosingPanel> toAskAbout(const std::vector<ClosingPanel>& panels) const;
  bool closes(const ClosingPanel& panel) const { return scope_ == Scope::App || panel.id == panel_; }

  Scope scope_ = Scope::None;
  uint64_t panel_ = 0;
  UnsavedPolicy remembered_ = UnsavedPolicy::Ask;
  std::vector<ClosingPanel> question_;
  bool saves_ = false;
  bool dontSave_ = false;
  bool cancelled_ = false;
  std::optional<uint64_t> savesPanel_;
  SaveAll saveAll_;
  std::optional<uint64_t> leavingSince_;
  std::optional<uint64_t> endingSince_;
  std::optional<uint64_t> endedNowSince_;
  bool forced_ = false;
  std::vector<StillGoing> filesWaitedFor_;
  uint64_t filesWaitedForSince_ = 0;
  bool offersToLeaveWithoutWaiting_ = false;
  bool leavesWithoutWaiting_ = false;
  std::optional<StillGoing> shownWait_;
  std::set<uint64_t> answered_;
};

}
