/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>
#include <string_view>

namespace bitoscope::gui_linux {

enum class GlfwWindowSystem {
  Wayland,
  X11,
};

struct WindowSystemEnvironment {
  std::optional<std::string_view> xdgSessionType;
  std::optional<std::string_view> waylandDisplay;
  std::optional<std::string_view> display;
};

GlfwWindowSystem expectedGlfwWindowSystem(const WindowSystemEnvironment& environment);

}
