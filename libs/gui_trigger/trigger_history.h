/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "saved_triggers.h"
#include "trigger_json.h"

namespace bitoscope::gui_trigger {

inline constexpr size_t kMostUndoneActions = 100;

struct TriggerState {
  trigger_file::TriggerFile trigger;
  TriggerHome home;
  std::optional<size_t> selected;
  bool operator==(const TriggerState&) const = default;
};

class TriggerHistory {
 public:
  void follow(const trigger_file::TriggerFile& trigger, const TriggerHome& home, std::optional<size_t> selected);
  void settle(const trigger_file::TriggerFile& trigger, const TriggerHome& home, std::optional<size_t> selected);
  void fileChanged(const TriggerHome& home, const std::string& name);

  bool canUndo() const { return !before_.empty(); }
  bool canRedo() const { return !after_.empty(); }
  std::optional<TriggerState> undo();
  std::optional<TriggerState> redo();

 private:
  struct Entry {
    TriggerState state;
    uint64_t origin = 0;
  };

  std::optional<Entry> now_;
  std::vector<Entry> before_;
  std::vector<Entry> after_;
  uint64_t origins_ = 0;
};

}
