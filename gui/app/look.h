/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <file_worker.h>
#include <icon_cache.h>
#include <logger.h>
#include <preferences.h>
#include <svg_raster.h>

#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>

#include "assets.h"
#include "platform_services.h"

namespace bitoscope::gui {

struct IconTextLook {
  std::optional<std::uint32_t> iconPixels{};
  float widestText = (std::numeric_limits<float>::max)();
  bool alwaysWidest = false;
  bool selected = false;
  bool dimmed = false;
};

class Look {
 public:
  Look(PlatformServices& platform, log::Logger& logger, gui_file_work::FileWorker& files,
       const gui_prefs::Preferences& preferences);
  Look(const Look&) = delete;
  Look& operator=(const Look&) = delete;

  void start(float dpiScale);
  void loadIcons(const std::filesystem::path& assetDirectory);
  void loadFont();

  void setDpiScale(float dpiScale);
  void systemThemeChanged();
  void preferencesChanged() { styleIsOld_ = true; }
  void refresh();
  void forgetTextures() { icons_.clear(); }
  void logProblems();

  bool dark() const;
  bool systemIsDark() const { return systemDark_; }
  float scale() const;
  std::uint32_t iconPixels() const;
  float iconButtonWidth() const;
  std::uint64_t fontSerial() const { return fontSerial_; }

  bool iconButton(const char* id, Icon icon, const char* tip, bool mirrored = false, bool selected = false);
  bool iconButtonSized(const char* id, Icon icon, std::uint32_t pixels, const char* tip, bool mirrored = false,
                       bool selected = false);
  bool iconTextButton(const char* id, Icon icon, const std::string& label, const IconTextLook& look = {});

 private:
  void applyStyle();
  void installFont(const FontAsset& font);
  svg_raster::Rgba8 iconColor() const;
  gui_icons::TextureHandle iconTexture(Icon icon, std::uint32_t layoutPixels);

  PlatformServices& platform_;
  log::Logger& logger_;
  gui_file_work::FileWorker& files_;
  const gui_prefs::Preferences& preferences_;
  gui_icons::IconCache icons_;
  std::filesystem::path assetDirectory_;
  float dpiScale_ = 1.0f;
  bool systemDark_ = false;
  bool styleIsOld_ = false;
  std::uint64_t fontAsked_ = 0;
  ImFont* installedFont_ = nullptr;
  std::uint64_t fontSerial_ = 0;
};

}
