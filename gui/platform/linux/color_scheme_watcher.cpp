/*
 * SPDX-License-Identifier: MIT
 */

#include "color_scheme_watcher.h"

#include "portal_settings.h"

#include <dbus/dbus.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <utility>

namespace bitoscope::gui::linux_platform {

namespace {

constexpr const char* kNamespace = "org.freedesktop.appearance";
constexpr const char* kKey = "color-scheme";
constexpr const char* kCursorNamespace = "org.gnome.desktop.interface";
constexpr const char* kCursorThemeKey = "cursor-theme";
constexpr const char* kCursorSizeKey = "cursor-size";

const char* schemeName(gui_linux::ColorScheme scheme) {
  switch (scheme) {
  case gui_linux::ColorScheme::PreferDark:
    return "prefer dark";
  case gui_linux::ColorScheme::PreferLight:
    return "prefer light";
  case gui_linux::ColorScheme::NoPreference:
    break;
  }
  return "no preference";
}

std::string busErrorText(const DBusError& error) {
  return dbus_error_is_set(&error) != 0 ? std::format("{}: {}", error.name, error.message)
                                        : std::string("no error");
}

}

ColorSchemeWatcher::ColorSchemeWatcher(std::function<void()> onChange)
    : onChange_(std::move(onChange)), stopEvent_(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {
  if (stopEvent_ < 0) {
    note(std::format("Desktop theme: no event for stopping watcher (errno {}); theme is "
                     "read once and not followed",
                     errno));
  }
  thread_ = std::thread([this] { run(); });
}

ColorSchemeWatcher::~ColorSchemeWatcher() {
  if (stopEvent_ >= 0) {
    const std::uint64_t one = 1;
    [[maybe_unused]] const ssize_t written = write(stopEvent_, &one, sizeof(one));
  }
  if (thread_.joinable()) {
    thread_.join();
  }
  if (stopEvent_ >= 0) {
    close(stopEvent_);
  }
}

void ColorSchemeWatcher::assume(gui_linux::ColorScheme lastTime) {
  std::lock_guard lock(mutex_);
  gui_linux::assumeColorScheme(state_, lastTime);
}

gui_linux::ColorScheme ColorSchemeWatcher::current() {
  std::lock_guard lock(mutex_);
  return state_.scheme;
}

CursorOfDesktop ColorSchemeWatcher::cursor() {
  std::lock_guard lock(mutex_);
  return cursor_;
}

void ColorSchemeWatcher::readCursor(DBusConnection* connection) {
  const std::expected<PortalValue, std::string> theme =
    readPortalSetting(connection, kCursorNamespace, kCursorThemeKey);
  if (!theme) {
    return;
  }
  const std::expected<PortalValue, std::string> size = readPortalSetting(connection, kCursorNamespace, kCursorSizeKey);
  std::lock_guard lock(mutex_);
  cursor_ = {.theme = theme->text, .size = size ? size->number : std::nullopt};
}

std::vector<std::string> ColorSchemeWatcher::takeNotes() {
  std::lock_guard lock(mutex_);
  return std::exchange(notes_, {});
}

void ColorSchemeWatcher::note(std::string line) {
  std::lock_guard lock(mutex_);
  notes_.push_back(std::move(line));
}

void ColorSchemeWatcher::publish(gui_linux::ColorScheme scheme) {
  bool changed = false;
  {
    std::lock_guard lock(mutex_);
    changed = gui_linux::applyColorSchemeAnswer(state_, scheme);
  }
  if (changed && onChange_) {
    onChange_();
  }
}

void ColorSchemeWatcher::run() {
  DBusError error;
  dbus_error_init(&error);
  DBusConnection* connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
  if (connection == nullptr) {
    note(std::format("Desktop theme: no session D-Bus ({}); using light theme", busErrorText(error)));
    dbus_error_free(&error);
    publish(gui_linux::ColorScheme::NoPreference);
    return;
  }
  dbus_connection_set_exit_on_disconnect(connection, FALSE);

  const std::string rule = std::format(
    "type='signal',sender='{}',path='{}',interface='{}',member='SettingChanged',arg0='{}',arg1='{}'",
    kPortalService, kPortalPath, kPortalSettingsInterface, kNamespace, kKey);
  dbus_bus_add_match(connection, rule.c_str(), &error);
  const bool subscribed = dbus_error_is_set(&error) == 0;
  if (!subscribed) {
    note(std::format("Desktop theme: changes cannot be followed ({})", busErrorText(error)));
  }
  dbus_error_free(&error);

  const std::expected<PortalValue, std::string> value = readPortalSetting(connection, kNamespace, kKey);
  if (value && value->number) {
    const gui_linux::ColorScheme scheme = gui_linux::colorSchemeFromPortal(*value->number);
    note(std::format("Desktop theme: portal's {} {} is {} ({}){}", kNamespace, kKey,
                     *value->number, schemeName(scheme), subscribed ? ", followed" : ""));
    publish(scheme);
  } else {
    note(std::format("Desktop theme: portal's {} {} could not be read ({}); using light "
                     "theme{}",
                     kNamespace, kKey, value ? "not uint32" : value.error(),
                     subscribed ? " until it says otherwise" : ""));
    publish(gui_linux::ColorScheme::NoPreference);
  }
  readCursor(connection);

  int busFd = -1;
  if (subscribed && stopEvent_ >= 0 && !dbus_connection_get_unix_fd(connection, &busFd)) {
    note("Desktop theme: bus connection has no socket to wait on; changes are not followed");
  }
  while (busFd >= 0) {
    dbus_connection_read_write(connection, 0);
    while (DBusMessage* message = dbus_connection_pop_message(connection)) {
      if (const std::optional<PortalValue> changed = changedPortalSetting(message, kNamespace, kKey);
          changed && changed->number) {
        publish(gui_linux::colorSchemeFromPortal(*changed->number));
      }
      dbus_message_unref(message);
    }
    if (!dbus_connection_get_is_connected(connection)) {
      note("Desktop theme: session D-Bus went away; changes are no longer followed");
      break;
    }
    pollfd fds[2] = {{busFd, POLLIN, 0}, {stopEvent_, POLLIN, 0}};
    if (poll(fds, 2, -1) < 0) {
      if (errno == EINTR) {
        continue;
      }
      note(std::format("Desktop theme: waiting for changes failed (errno {}); no longer followed",
                       errno));
      break;
    }
    if ((fds[1].revents & POLLIN) != 0) {
      break;
    }
  }
  dbus_connection_close(connection);
  dbus_connection_unref(connection);
}

}
