/*
 * SPDX-License-Identifier: MIT
 */

#include "frame_loop.h"

#include <utility>

namespace bitoscope::gui_frame_pacing {

WindowVisibility windowVisibility(bool iconified, bool occluded, int framebufferWidth, int framebufferHeight) {
  if (iconified || framebufferWidth <= 0 || framebufferHeight <= 0) {
    return WindowVisibility::Minimized;
  }
  if (occluded) {
    return WindowVisibility::Occluded;
  }
  return WindowVisibility::Visible;
}

FramePacingInput framePacingInput(const WindowObservation& window, const AppObservation& app, int lastDrawnWidth,
                                  int lastDrawnHeight) {
  FramePacingInput input;
  input.window = windowVisibility(window.iconified, window.occluded, window.framebufferWidth, window.framebufferHeight);
  input.reduceIdleFrameRate = app.reduceIdleFrameRate;
  input.inputSeen = window.eventsHandled || window.testHookBusy;
  input.backgroundChanged = app.backgroundChanged;
  input.windowChanged = window.changePending || window.framebufferWidth != lastDrawnWidth ||
                        window.framebufferHeight != lastDrawnHeight;
  input.captureRunning = app.captureRunning;
  input.captureAdvanced = app.captureAdvanced;
  input.asyncWorkInFlight = app.asyncWorkInFlight;
  input.uiNeedsMore = app.uiNeedsMore;
  return input;
}

FrameLoop::FrameLoop(FrameLoopHooks hooks) : hooks_(std::move(hooks)) {}

void FrameLoop::run() {
  for (;;) {
    hooks_.handleEvents();
    if (hooks_.closeRequested()) {
      return;
    }
    if (const std::optional<std::uint32_t> pauseMs = pass()) {
      hooks_.wait(*pauseMs);
    }
  }
}

void FrameLoop::passWhileSystemHoldsWindow() {
  if (!inPass_ && !hooks_.closeRequested()) {
    pass();
  }
}

std::optional<std::uint32_t> FrameLoop::pass() {
  inPass_ = true;
  const WindowObservation window = hooks_.observeWindow();
  const AppObservation app = hooks_.pumpBackground();
  const FrameDecision decision =
    pacer_.decide(framePacingInput(window, app, lastDrawnWidth_, lastDrawnHeight_), hooks_.nowMs());
  if (decision.render) {
    hooks_.drawFrame();
    pacer_.frameRendered();
    lastDrawnWidth_ = window.framebufferWidth;
    lastDrawnHeight_ = window.framebufferHeight;
  }
  inPass_ = false;
  return decision.render ? std::nullopt : std::optional(decision.waitTimeoutMs);
}

}
