/*
 * SPDX-License-Identifier: MIT
 */

#include "wayland_connection.h"

#include "dynamic_library.h"
#include "hang_up_watch.h"

namespace bitoscope::gui::linux_platform {

WaylandConnection::WaylandConnection(wl_display* display) : display_(display) {
  if (display_ == nullptr) return;
  if (void* const library = dlopen("libwayland-client.so.0", RTLD_LAZY | RTLD_LOCAL)) {
    resolve(library, "wl_display_get_error", errorOf_);
    resolve(library, "wl_display_get_fd", socketOf_);
  }
}

bool WaylandConnection::isGone() const {
  return (display_ != nullptr && errorOf_ != nullptr && errorOf_(display_) != 0) || hasHungUp(socket());
}

}
