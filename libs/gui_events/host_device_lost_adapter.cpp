/*
 * SPDX-License-Identifier: MIT
 */

#include "host_device_lost_adapter.h"

#include <string>

namespace bitoscope::gui_events {

std::function<void(std::string_view, uint64_t, std::string_view)> makePostingHostDeviceLost(GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, uint64_t opening, std::string_view reason) {
    std::string id(driverDeviceId);
    std::string why(reason);
    queue.post([id, opening, why](const GuiEventHandlers& handlers) {
      if (handlers.onHostDeviceLost) handlers.onHostDeviceLost(id, opening, why);
    });
  };
}

std::function<void(std::string_view, uint64_t, std::string_view)> makePostingDriverClosed(GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, uint64_t opening, std::string_view reason) {
    std::string id(driverDeviceId);
    std::string why(reason);
    queue.post([id, opening, why](const GuiEventHandlers& handlers) {
      if (handlers.onDriverClosed) handlers.onDriverClosed(id, opening, why);
    });
  };
}

std::function<void(std::string_view, const bitoscope::ipc::OpenProgress&)> makePostingOpenProgress(
    GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress) {
    std::string id(driverDeviceId);
    queue.post([id, progress](const GuiEventHandlers& handlers) {
      if (handlers.onOpenProgress) handlers.onOpenProgress(id, progress);
    });
  };
}

}
