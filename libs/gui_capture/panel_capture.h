/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <vector>

#include "capture_outcome.h"
#include "capture_saving.h"
#include "capture_trim.h"
#include "progress.h"

namespace bitoscope::gui_capture {

class PanelCapture {
 public:
  const std::optional<CaptureOutcome>& kept() const { return kept_; }
  bool hasUnsavedCapture() const;
  bool viewUnsaved() const { return kept_ && kept_->saving->viewUnsaved(); }
  void markViewEdited();
  bool decodersUnsaved() const { return kept_ && kept_->saving->decodersUnsaved(); }
  void markDecodersEdited();
  void release();
  std::expected<void, std::string> trim(TrimSide side, uint64_t at);

  void started(uint64_t run);
  bool running() const { return run_.has_value(); }
  std::optional<uint64_t> run() const { return run_; }

  bool requestStop();
  bool stopRequested() const { return stopRequested_; }

  void progress(uint64_t run, const bitoscope::acquisition::Progress& progress);
  const std::optional<bitoscope::acquisition::Progress>& lastProgress() const { return progress_; }
  void retrying(uint64_t run, const bitoscope::acquisition::AcquireRetry& retry);
  const std::vector<bitoscope::acquisition::AcquireRetry>& retries() const { return retries_; }

  void stoppedEmpty(uint64_t run);
  bool endedEmpty() const { return endedEmpty_; }
  void finished(uint64_t run, CaptureOutcome outcome);
  void finishedUnshown(uint64_t run);
  void show(CaptureOutcome outcome);

  const std::optional<std::string>& lastError() const { return lastError_; }

  enum class SaveBlocked { NoCapture, Running, Saving, Repeating, DecodersStarting };
  std::optional<SaveBlocked> saveBlocked(bool repeating = false) const;

  const std::optional<KnownFile>& knownFile() const;
  bool saving() const { return kept_ && kept_->saving->underWay(); }

  void loaded(CaptureOutcome outcome, KnownFile file);
  bool fromFile() const { return fromFile_; }

 private:
  std::optional<CaptureOutcome> kept_;
  bool fromFile_ = false;
  std::optional<uint64_t> run_;
  bool stopRequested_ = false;
  bool endedEmpty_ = false;
  std::optional<bitoscope::acquisition::Progress> progress_;
  std::vector<bitoscope::acquisition::AcquireRetry> retries_;
  std::optional<std::string> lastError_;
};

}
