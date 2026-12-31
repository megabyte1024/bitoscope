/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string_view>

#include "acquisition.h"
#include "gui_event_queue.h"

namespace bitoscope::gui_capture {

class PostingAcquisitionEvents final : public bitoscope::acquisition::AcquisitionEvents {
 public:
  PostingAcquisitionEvents(bitoscope::gui_events::GuiEventQueue& queue, uint64_t run);

  void started(uint32_t device, std::string_view driverDeviceId, uint64_t captureId) override;
  void warning(uint32_t device, const bitoscope::acquisition::AcquireWarning& warn) override;
  bool wantsProgress() const override;
  void progress(uint32_t device, uint64_t nowMs, const bitoscope::acquisition::Progress& snapshot) override;
  void stepCounts(uint32_t device, const bitoscope::trigger_row::StepCounts& counts) override;
  void retrying(uint32_t device, const bitoscope::acquisition::AcquireRetry& retry) override;
  void stoppedEmpty() override;

 private:
  bitoscope::gui_events::GuiEventQueue& queue_;
  uint64_t run_ = 0;
};

}
