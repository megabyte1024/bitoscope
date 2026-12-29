/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <color_scheme.h>
#include <color_scheme_state.h>

#include <dbus/dbus.h>

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace bitoscope::gui::linux_platform {

struct CursorOfDesktop {
  std::optional<std::string> theme;
  std::optional<std::uint32_t> size;
};

class ColorSchemeWatcher {
 public:
  explicit ColorSchemeWatcher(std::function<void()> onChange);
  ~ColorSchemeWatcher();
  ColorSchemeWatcher(const ColorSchemeWatcher&) = delete;
  ColorSchemeWatcher& operator=(const ColorSchemeWatcher&) = delete;

  void assume(gui_linux::ColorScheme lastTime);
  gui_linux::ColorScheme current();
  CursorOfDesktop cursor();

  std::vector<std::string> takeNotes();

 private:
  void run();
  void publish(gui_linux::ColorScheme scheme);
  void note(std::string line);
  void readCursor(DBusConnection* connection);

  std::function<void()> onChange_;
  int stopEvent_ = -1;

  std::mutex mutex_;
  gui_linux::ColorSchemeState state_;
  CursorOfDesktop cursor_;
  std::vector<std::string> notes_;

  std::thread thread_;
};

}
