/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_run.h"

#include <utility>

namespace bitoscope::gui_capture {

CaptureRun::CaptureRun(uint64_t id, End end) : id_(id), end_(std::move(end)) {}

CaptureRun::~CaptureRun() { abandon(); }

CaptureRun::CaptureRun(CaptureRun&& other) noexcept
    : id_(std::exchange(other.id_, 0)), end_(std::exchange(other.end_, nullptr)) {}

CaptureRun& CaptureRun::operator=(CaptureRun&& other) noexcept {
  if (this == &other) return *this;
  abandon();
  id_ = std::exchange(other.id_, 0);
  end_ = std::exchange(other.end_, nullptr);
  return *this;
}

void CaptureRun::stop() const {
  if (id_ != 0 && end_) end_(id_, RunEnding::Stop);
}

void CaptureRun::abandon() {
  if (id_ != 0 && end_) end_(id_, RunEnding::Abandon);
}

}
