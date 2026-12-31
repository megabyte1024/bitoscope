/*
 * SPDX-License-Identifier: MIT
 */

#include "host_device_lost_adapter.h"

#include <string>

#include "device_events.h"

namespace bitoscope::gui_devices {

std::function<void(std::string_view, uint64_t, std::string_view)> makePostingHostDeviceLost(
    bitoscope::gui_events::GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, uint64_t opening, std::string_view reason) {
    queue.tell(&DeviceEvents::onHostDeviceLost, std::string(driverDeviceId), opening, std::string(reason));
  };
}

std::function<void(std::string_view, uint64_t, std::string_view)> makePostingDriverClosed(
    bitoscope::gui_events::GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, uint64_t opening, std::string_view reason) {
    queue.tell(&DeviceEvents::onDriverClosed, std::string(driverDeviceId), opening, std::string(reason));
  };
}

std::function<void(std::string_view, const bitoscope::ipc::OpenProgress&)> makePostingOpenProgress(
    bitoscope::gui_events::GuiEventQueue& queue) {
  return [&queue](std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress) {
    queue.tell(&DeviceEvents::onOpenProgress, std::string(driverDeviceId), progress);
  };
}

}
