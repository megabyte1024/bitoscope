/*
 * SPDX-License-Identifier: MIT
 */

#include "panel_capture.h"

#include <utility>

namespace bitoscope::gui_capture {

bool PanelCapture::hasUnsavedCapture() const { return kept_ && kept_->saving->unsaved(); }

void PanelCapture::markViewEdited() {
  if (kept_) kept_->saving->viewEdited();
}

void PanelCapture::markDecodersEdited() {
  if (kept_) kept_->saving->decodersEdited();
}

const std::optional<KnownFile>& PanelCapture::knownFile() const {
  static const std::optional<KnownFile> none;
  return kept_ ? kept_->saving->file() : none;
}

void PanelCapture::release() {
  kept_.reset();
  fromFile_ = false;
}

std::expected<void, std::string> PanelCapture::trim(TrimSide side, uint64_t at) {
  if (run_) return std::unexpected(std::string("capture is running; trim after it ends"));
  if (saving()) return std::unexpected(std::string("capture is being saved; trim it after saving ends"));
  if (!kept_) return std::unexpected(std::string("there is no capture to trim"));
  auto trimmed = trimmedOutcome(*kept_, side, at);
  if (!trimmed) return std::unexpected(std::move(trimmed.error()));
  kept_ = std::move(*trimmed);
  return {};
}

void PanelCapture::started(uint64_t run) {
  run_ = run;
  stopRequested_ = false;
  endedEmpty_ = false;
  progress_.reset();
  retries_.clear();
  lastError_.reset();
}

bool PanelCapture::requestStop() {
  if (!run_.has_value() || stopRequested_) return false;
  stopRequested_ = true;
  return true;
}

void PanelCapture::progress(uint64_t run, const bitoscope::acquisition::Progress& progress) {
  if (run_ == run) progress_ = progress;
}

void PanelCapture::retrying(uint64_t run, const bitoscope::acquisition::AcquireRetry& retry) {
  if (run_ == run) retries_.push_back(retry);
}

std::optional<PanelCapture::SaveBlocked> PanelCapture::saveBlocked(bool repeating) const {
  if (repeating) return SaveBlocked::Repeating;
  if (run_.has_value()) return SaveBlocked::Running;
  if (!kept_.has_value()) return SaveBlocked::NoCapture;
  if (saving()) return SaveBlocked::Saving;
  return std::nullopt;
}

void PanelCapture::loaded(CaptureOutcome outcome, KnownFile file) {
  kept_ = std::move(outcome);
  kept_->saving->loadedFrom(std::move(file));
  fromFile_ = true;
  run_.reset();
  stopRequested_ = false;
  endedEmpty_ = false;
  lastError_.reset();
}

void PanelCapture::stoppedEmpty(uint64_t run) {
  if (run_ == run) endedEmpty_ = true;
}

void PanelCapture::finishedUnshown(uint64_t run) {
  if (run_ != run) return;
  run_.reset();
  stopRequested_ = false;
  endedEmpty_ = false;
  lastError_.reset();
}

void PanelCapture::show(CaptureOutcome outcome) {
  kept_ = std::move(outcome);
  fromFile_ = false;
}

void PanelCapture::finished(uint64_t run, CaptureOutcome outcome) {
  if (run_ != run) return;
  if (outcome.kept()) {
    finishedUnshown(run);
    show(std::move(outcome));
  } else {
    run_.reset();
    stopRequested_ = false;
    lastError_ = std::move(outcome.message);
  }
}

}
