/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <memory>

#include "clipboard_thread.h"

namespace bitoscope::gui::linux_platform {

std::unique_ptr<ClipboardConnection> makeX11Clipboard();

}
