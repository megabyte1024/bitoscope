/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <device_status.h>

#include <string>
#include <string_view>

namespace bitoscope::gui {

std::string driverVersionLine(std::string_view driver, std::string_view version);

std::string reasonText(gui_devices::ReasonWords words);

std::string reasonWithDetail(gui_devices::ReasonWords words, const std::string& detail);

}
