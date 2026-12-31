/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <string>
#include <string_view>

#include "acquisition.h"
#include "progress.h"

namespace bitoscope::gui_capture {

struct CaptureEvents {
  std::function<void(uint64_t run, uint32_t device, std::string_view driverDeviceId, uint64_t captureId)> onStarted;
  std::function<void(uint64_t run, uint32_t device, const bitoscope::acquisition::AcquireWarning& warning)> onWarning;
  std::function<void(uint64_t run, uint32_t device, uint64_t nowMs, const bitoscope::acquisition::Progress& progress)>
      onProgress;
  std::function<void(uint64_t run, uint32_t device, const bitoscope::trigger_row::StepCounts& counts)> onStepCounts;
  std::function<void(uint64_t run, uint32_t device, const bitoscope::acquisition::AcquireRetry& retry)> onRetrying;
  std::function<void(uint64_t run)> onStoppedEmpty;
  std::function<void(uint64_t run, const std::expected<bitoscope::acquisition::SessionResult, std::string>& result)>
      onCaptureFinished;
};

}
