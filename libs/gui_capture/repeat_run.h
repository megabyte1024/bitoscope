/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "capture_outcome.h"
#include "repeat_limits.h"

namespace bitoscope::gui_capture {

enum class RepeatEnd { StoppedByUser, DeviceGone, Refused, TooManyFailures, FileNotSaved };

using acquisition::kFailuresInARow;
using acquisition::kWaitAfterFailureMs;

class RepeatRun {
 public:
  void begin(uint64_t waitMs);
  void stop();
  void refused();
  void deviceGone();
  void notSaved();
  void finished(OutcomeKind kind, bool deviceGone, uint64_t nowMs);
  void stoppedEmpty();
  bool takeDue(uint64_t nowMs, bool listIsSaving);
  std::optional<uint64_t> dueInMs(uint64_t nowMs) const;
  bool on() const { return on_; }
  uint64_t captured() const { return captured_; }
  uint64_t failed() const { return failed_; }
  std::optional<RepeatEnd> ended() const { return ended_; }

 private:
  void end(RepeatEnd reason);

  uint64_t waitMs_ = 0;
  bool on_ = false;
  uint64_t captured_ = 0;
  uint64_t failed_ = 0;
  uint32_t failuresInARow_ = 0;
  std::optional<uint64_t> dueMs_;
  std::optional<RepeatEnd> ended_;
};

}
