/*
 * SPDX-License-Identifier: MIT
 */

#include "device_watcher_adapter.h"

#include <string_view>
#include <utility>

#include "device_events.h"

namespace bitoscope::gui_devices {

bitoscope::host::DeviceWatcherEvents makePostingDeviceWatcherEvents(bitoscope::gui_events::GuiEventQueue& queue,
                                                                    std::string driver) {
  const std::string name = std::move(driver);
  bitoscope::host::DeviceWatcherEvents events;
  events.onListed = [&queue, name](const bitoscope::ipc::DeviceList& list) {
    queue.tell(&DeviceEvents::onDevicesListed, name, list);
  };
  events.onDeviceAppeared = [&queue, name](const bitoscope::ipc::DeviceInfo& device) {
    queue.tell(&DeviceEvents::onDeviceAppeared, name, device);
  };
  events.onDeviceLost = [&queue, name](std::string_view deviceId, std::string_view reason) {
    queue.tell(&DeviceEvents::onDeviceLost, name, std::string(deviceId), std::string(reason));
  };
  events.onEnded = [&queue, name](const bitoscope::host::WatchEnd& end) {
    queue.tell(&DeviceEvents::onWatchEnded, name, end.cause);
  };
  return events;
}

}
