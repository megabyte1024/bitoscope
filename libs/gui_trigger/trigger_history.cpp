/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_history.h"

#include <utility>

namespace bitoscope::gui_trigger {

void TriggerHistory::follow(const trigger_file::TriggerFile& trigger, const TriggerHome& home,
                            std::optional<size_t> selected) {
  if (!now_) {
    now_ = Entry{{trigger, home, selected}, origins_};
    return;
  }
  const bool otherTrigger = home != now_->state.home;
  if (!otherTrigger && trigger == now_->state.trigger) {
    now_->state.selected = selected;
    return;
  }
  const uint64_t origin = otherTrigger ? ++origins_ : now_->origin;
  before_.push_back(std::move(*now_));
  if (before_.size() > kMostUndoneActions) before_.erase(before_.begin());
  after_.clear();
  now_ = Entry{{trigger, home, selected}, origin};
}

void TriggerHistory::settle(const trigger_file::TriggerFile& trigger, const TriggerHome& home,
                            std::optional<size_t> selected) {
  if (!now_) {
    follow(trigger, home, selected);
  } else {
    now_->state = {trigger, home, selected};
  }
}

void TriggerHistory::fileChanged(const TriggerHome& home, const std::string& name) {
  if (!now_) return;
  const auto change = [&, origin = now_->origin](Entry& entry) {
    if (entry.origin != origin) return;
    entry.state.home = home;
    entry.state.trigger.name = name;
  };
  for (Entry& entry : before_) change(entry);
  for (Entry& entry : after_) change(entry);
  change(*now_);
}

std::optional<TriggerState> TriggerHistory::undo() {
  if (before_.empty()) return std::nullopt;
  after_.push_back(std::exchange(*now_, std::move(before_.back())));
  before_.pop_back();
  return now_->state;
}

std::optional<TriggerState> TriggerHistory::redo() {
  if (after_.empty()) return std::nullopt;
  before_.push_back(std::exchange(*now_, std::move(after_.back())));
  after_.pop_back();
  return now_->state;
}

}
