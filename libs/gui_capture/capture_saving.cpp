/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_saving.h"

#include <utility>

namespace bitoscope::gui_capture {

void CaptureSaving::loadedFrom(KnownFile file) {
  file_ = std::move(file);
  stored_ = edits_;
}

void CaptureSaving::fileHoldsNow(const capture::EditsInFile& edits) {
  if (!file_) return;
  if (edits.view != file_->edits.view) viewMayNotBeInFile();
  if (edits.decoders != file_->edits.decoders) decodersEdited();
}

std::optional<CaptureSaving::Save> CaptureSaving::Save::of(std::shared_ptr<CaptureSaving> capture) {
  if (capture->underWay_) return std::nullopt;
  capture->underWay_ = true;
  capture->lastError_.reset();
  return Save(std::move(capture));
}

CaptureSaving::Save& CaptureSaving::Save::operator=(Save&& other) noexcept {
  if (this != &other) {
    end();
    capture_ = std::move(other.capture_);
    written_ = other.written_;
  }
  return *this;
}

void CaptureSaving::Save::writesTo(std::string fileName) {
  written_ = capture_->edits_;
  capture_->beingWritten_ = std::move(fileName);
}

void CaptureSaving::Save::saved(KnownFile file) {
  capture_->file_ = std::move(file);
  capture_->stored_ = written_;
  end();
}

void CaptureSaving::Save::savedInPlace(const capture::EditsInFile& edits) {
  const bool replacedByAnotherCapture = !capture_->file_;
  if (!replacedByAnotherCapture) {
    capture_->file_->edits = edits;
    capture_->stored_ = written_;
  }
  end();
}

void CaptureSaving::Save::failed(std::string why) {
  capture_->lastError_ = std::move(why);
  end();
}

void CaptureSaving::Save::end() {
  const auto capture = std::exchange(capture_, nullptr);
  if (!capture) return;
  capture->underWay_ = false;
  capture->beingWritten_.clear();
}

}
