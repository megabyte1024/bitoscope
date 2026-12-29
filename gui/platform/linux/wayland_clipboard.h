/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <memory>

#include "clipboard_thread.h"

struct wl_display;

namespace bitoscope::gui::linux_platform {

std::unique_ptr<ClipboardConnection> makeWaylandClipboard(wl_display* display);

}
