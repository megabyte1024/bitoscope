/*
 * SPDX-License-Identifier: MIT
 */

#include "repeat_run.h"

#include <algorithm>

namespace bitoscope::gui_capture {

void RepeatRun::begin(uint64_t waitMs) {
  *this = RepeatRun{};
  waitMs_ = waitMs;
  on_ = true;
}

void RepeatRun::stop() {
  if (on_) end(RepeatEnd::StoppedByUser);
}

void RepeatRun::refused() {
  if (on_) end(RepeatEnd::Refused);
}

void RepeatRun::notSaved() {
  if (on_) end(RepeatEnd::FileNotSaved);
}

void RepeatRun::finished(OutcomeKind kind, bool deviceGone, uint64_t nowMs) {
  const bool kept = kind != OutcomeKind::Failed;
  if (!on_) {
    if (ended_) ++(kept ? captured_ : failed_);
    return;
  }
  if (kept) {
    ++captured_;
    failuresInARow_ = 0;
    if (kind == OutcomeKind::ShortStoppedByUser || kind == OutcomeKind::ShortStoppedWithSession) {
      end(RepeatEnd::StoppedByUser);
    } else {
      dueMs_ = nowMs + waitMs_;
    }
    return;
  }
  ++failed_;
  ++failuresInARow_;
  if (deviceGone) {
    end(RepeatEnd::DeviceGone);
  } else if (failuresInARow_ >= kFailuresInARow) {
    end(RepeatEnd::TooManyFailures);
  } else {
    dueMs_ = nowMs + std::max(waitMs_, kWaitAfterFailureMs);
  }
}

void RepeatRun::stoppedEmpty() {
  if (on_) end(RepeatEnd::StoppedByUser);
}

void RepeatRun::deviceGone() {
  if (on_) end(RepeatEnd::DeviceGone);
}

std::optional<uint64_t> RepeatRun::dueInMs(uint64_t nowMs) const {
  if (!dueMs_) return std::nullopt;
  return nowMs < *dueMs_ ? *dueMs_ - nowMs : 0;
}

bool RepeatRun::takeDue(uint64_t nowMs, bool listIsSaving) {
  if (listIsSaving || !dueMs_ || nowMs < *dueMs_) return false;
  dueMs_.reset();
  return true;
}

void RepeatRun::end(RepeatEnd reason) {
  on_ = false;
  dueMs_.reset();
  ended_ = reason;
}

}
