/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>

#include "acquisition.h"
#include "capture_settings.h"
#include "gui_event_queue.h"
#include "live_capture_slot.h"
#include "memory_ledger.h"

namespace bitoscope::gui_capture {

struct RunControl {
  std::stop_source stop;
  std::stop_source abandon;
};

using AcquireSessionFn = std::function<std::expected<bitoscope::acquisition::SessionResult, std::string>(
    std::span<const bitoscope::acquisition::SessionDevice> devices,
    const bitoscope::acquisition::SessionRequest& session, const bitoscope::acquisition::AcquisitionSeams& seams,
    bitoscope::acquisition::AcquisitionEvents& events)>;

struct CaptureRunSetup {
  uint64_t run = 0;
  bitoscope::host::pipe::DriverDevice device;
  bitoscope::host::FacetTransport* transport = nullptr;
  CaptureRequest request;
  std::function<std::optional<std::string>()> driverClosed;
  std::function<std::optional<std::string>()> deviceLost;
  std::function<std::optional<bitoscope::ipc::la::CaptureEnded>(uint64_t captureId)> captureEnded;
  std::shared_ptr<bitoscope::capture::CaptureMemory> memory;
  std::optional<bitoscope::acquisition::MemoryPromise> promised;
  bitoscope::capture::BlockSource* blocks = nullptr;
  std::function<uint64_t()> nowMs;
  std::function<void(uint64_t)> sleepMs;
  std::shared_ptr<bitoscope::trigger_items::SourceMaker> triggerDecoders;
};

void runCapture(const CaptureRunSetup& setup, const RunControl& control, bitoscope::gui_events::GuiEventQueue& queue,
                LiveCaptureSlot& slot, const AcquireSessionFn& acquire);

}
