/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

#include "gui_event_queue.h"
#include "ipc_messages.h"

namespace bitoscope::gui_events {

std::function<void(std::string_view driverDeviceId, uint64_t opening, std::string_view reason)>
makePostingHostDeviceLost(GuiEventQueue& queue);

std::function<void(std::string_view driverDeviceId, uint64_t opening, std::string_view reason)>
makePostingDriverClosed(GuiEventQueue& queue);

std::function<void(std::string_view driverDeviceId, const bitoscope::ipc::OpenProgress& progress)> makePostingOpenProgress(
    GuiEventQueue& queue);

}
