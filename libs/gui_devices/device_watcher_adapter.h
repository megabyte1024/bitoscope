/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>

#include "device_watcher.h"
#include "gui_event_queue.h"

namespace bitoscope::gui_devices {

bitoscope::host::DeviceWatcherEvents makePostingDeviceWatcherEvents(bitoscope::gui_events::GuiEventQueue& queue,
                                                                    std::string driver);

}
