/*
 * SPDX-License-Identifier: MIT
 */

#include "run_capture.h"

#include <chrono>
#include <exception>
#include <format>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "failure_as_error.h"
#include "posting_acquisition_events.h"

namespace bitoscope::gui_capture {

void runCapture(const CaptureRunSetup& setup, const RunControl& control, bitoscope::gui_events::GuiEventQueue& queue,
                LiveCaptureSlot& slot, const AcquireSessionFn& acquire) {
  using Result = std::expected<bitoscope::acquisition::SessionResult, std::string>;
  const uint64_t run = setup.run;
  Result result = std::unexpected(std::string("capture did not run"));
  try {
    if (setup.transport == nullptr || setup.memory == nullptr || setup.blocks == nullptr) {
      result = std::unexpected(std::string("capture has no device connection or no memory to run on"));
    } else {
      std::vector<bitoscope::acquisition::SessionDevice> devices;
      devices.push_back(bitoscope::acquisition::SessionDevice{setup.device, *setup.transport, setup.request.request,
                                                              setup.driverClosed, setup.deviceLost,
                                                              setup.captureEnded});
      bitoscope::acquisition::SessionRequest session;
      session.promised = setup.promised;

      bitoscope::acquisition::AcquisitionSeams seams{*setup.memory, *setup.blocks};
      seams.samples_per_window = setup.request.samplesPerWindow;
      seams.now_ms = setup.nowMs ? setup.nowMs : [] {
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch())
                                         .count());
      };
      seams.sleep_ms = setup.sleepMs ? setup.sleepMs
                                     : [](uint64_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
      seams.stop = control.stop.get_token();
      seams.abandon = control.abandon.get_token();
      seams.on_session = [&slot](std::shared_ptr<bitoscope::capture::CaptureSession> attempt) {
        slot.set(std::move(attempt));
      };
      seams.trigger_decoders = setup.triggerDecoders.get();
      seams.on_memory_planned = [memory = setup.memory](std::shared_ptr<const bitoscope::capture::ArenaMemory> arena) {
        memory->takes(std::move(arena));
      };
      bitoscope::gui_events::PostingAcquisitionEvents events(queue, run);
      result = acquire(devices, session, seams, events);
    }
  } catch (...) {
    const std::string why = bitoscope::gui_events::textOf(std::current_exception());
    result = std::unexpected(std::format("capture failed: {}; nothing was saved", why));
  }
  slot.set(nullptr);
  if (setup.memory) setup.memory->ended();
  auto shared = std::make_shared<const Result>(std::move(result));
  queue.post([run, shared](const bitoscope::gui_events::GuiEventHandlers& handlers) {
    if (handlers.onCaptureFinished) handlers.onCaptureFinished(run, *shared);
  });
}

}
