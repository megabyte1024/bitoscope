/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct GLFWwindow;

namespace bitoscope::gui::linux_platform {

std::vector<std::string> setX11WindowIcon(GLFWwindow* window, const std::filesystem::path& assetDir);

}
