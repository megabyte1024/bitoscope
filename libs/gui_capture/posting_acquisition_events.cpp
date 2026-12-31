/*
 * SPDX-License-Identifier: MIT
 */

#include "posting_acquisition_events.h"

#include <string>

#include "capture_events.h"

namespace bitoscope::gui_capture {

PostingAcquisitionEvents::PostingAcquisitionEvents(bitoscope::gui_events::GuiEventQueue& queue, uint64_t run)
    : queue_(queue), run_(run) {}

void PostingAcquisitionEvents::started(uint32_t device, std::string_view driverDeviceId, uint64_t captureId) {
  queue_.tell(&CaptureEvents::onStarted, run_, device, std::string(driverDeviceId), captureId);
}

void PostingAcquisitionEvents::warning(uint32_t device, const bitoscope::acquisition::AcquireWarning& warn) {
  queue_.tell(&CaptureEvents::onWarning, run_, device, warn);
}

bool PostingAcquisitionEvents::wantsProgress() const { return true; }

void PostingAcquisitionEvents::progress(uint32_t device, uint64_t nowMs,
                                        const bitoscope::acquisition::Progress& snapshot) {
  queue_.tell(&CaptureEvents::onProgress, run_, device, nowMs, snapshot);
}

void PostingAcquisitionEvents::stepCounts(uint32_t device, const bitoscope::trigger_row::StepCounts& counts) {
  queue_.tell(&CaptureEvents::onStepCounts, run_, device, counts);
}

void PostingAcquisitionEvents::retrying(uint32_t device, const bitoscope::acquisition::AcquireRetry& retry) {
  queue_.tell(&CaptureEvents::onRetrying, run_, device, retry);
}

void PostingAcquisitionEvents::stoppedEmpty() { queue_.tell(&CaptureEvents::onStoppedEmpty, run_); }

}
