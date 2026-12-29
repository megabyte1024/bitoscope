/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

struct GLFWwindow;

namespace bitoscope::gui::linux_platform {

void setX11ThemeVariant(GLFWwindow* window, bool dark);

std::uint64_t x11WindowId(GLFWwindow* window);

}
