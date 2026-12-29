/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

struct wl_display;

namespace bitoscope::gui::linux_platform {

class WaylandConnection {
 public:
  explicit WaylandConnection(wl_display* display);

  bool isGone() const;
  int socket() const { return display_ != nullptr && socketOf_ != nullptr ? socketOf_(display_) : -1; }

 private:
  wl_display* display_;
  int (*errorOf_)(wl_display* display) = nullptr;
  int (*socketOf_)(wl_display* display) = nullptr;
};

}
