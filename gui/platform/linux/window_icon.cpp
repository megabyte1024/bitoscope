/*
 * SPDX-License-Identifier: MIT
 */

#include "window_icon.h"

#include <GLFW/glfw3.h>

#include <app_icon.h>
#include <whole_file.h>

#include <cstdint>
#include <format>
#include <optional>
#include <utility>

namespace bitoscope::gui::linux_platform {

namespace {

std::optional<std::string> readSvg(const std::filesystem::path& path, std::vector<std::string>& problems) {
  auto svg = whole_file::wholeTextOrReason(path);
  if (svg) {
    return std::move(*svg);
  }
  problems.push_back(std::format("Application icon not loaded: {}", svg.error()));
  return std::nullopt;
}

}

std::vector<std::string> setX11WindowIcon(GLFWwindow* window, const std::filesystem::path& assetDir) {
  std::vector<std::string> problems;
  gui_icons::AppIconSvgs svgs;
  svgs.full = readSvg(assetDir / "app_icon.svg", problems);
  svgs.small = readSvg(assetDir / "app_icon_small.svg", problems);
  gui_icons::AppIconSet set = gui_icons::rasterizeAppIcons(svgs, gui_icons::kWindowIconSizes);
  problems.insert(problems.end(), set.problems.begin(), set.problems.end());
  if (set.images.empty()) {
    return problems;
  }
  std::vector<GLFWimage> images;
  images.reserve(set.images.size());
  for (svg_raster::RgbaImage& image : set.images) {
    images.push_back(GLFWimage{static_cast<int>(image.width), static_cast<int>(image.height),
                               image.pixels.data()});
  }
  glfwSetWindowIcon(window, static_cast<int>(images.size()), images.data());
  return problems;
}

}
