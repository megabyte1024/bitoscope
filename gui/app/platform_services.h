/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <chosen_file.h>
#include <preferences.h>

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "waveform_renderer.h"

namespace bitoscope::gui {

class PlatformServices {
 public:
  virtual ~PlatformServices() = default;

  virtual bool systemUsesDarkTheme() = 0;

  struct SystemCursor {
    std::string theme;
    std::uint32_t size = 0;
  };
  virtual std::optional<SystemCursor> systemCursor() { return std::nullopt; }

  virtual std::vector<std::string> preferredUiLanguages() = 0;

  virtual std::vector<std::string> serialPorts() = 0;

  virtual void setWindowFrameDark(bool dark) = 0;

  virtual std::filesystem::path executableDirectory() = 0;

  std::filesystem::path configDirectory();

  std::filesystem::path preferencesFile();

  void setPreferencesFile(std::filesystem::path file);

  virtual std::optional<gui_prefs::WindowPlacement> windowPlacement() = 0;

  virtual gui_prefs::WindowSystem windowSystem() = 0;

  virtual void requestClose() = 0;

  virtual void setFullScreen(bool fullScreen) = 0;

  virtual bool isFullScreen() = 0;

  virtual std::expected<ImTextureID, std::string> createTexture(
    std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> rgba) = 0;

  virtual void destroyTexture(ImTextureID texture) = 0;

  virtual WaveformRenderer* waveformRenderer() = 0;

  virtual std::optional<std::string> environmentVariable(std::string_view name) = 0;

  virtual std::optional<std::filesystem::path> systemFontFile() = 0;

  virtual std::expected<void, std::string> openFolder(const std::filesystem::path& folder) {
    (void)folder;
    return std::unexpected(std::string("this platform cannot open folder yet"));
  }

  struct FileDialog {
    std::string title;
    std::string fileTypeName;
    std::string allFilesName;
    std::filesystem::path folder;
    std::string fileName;
    std::string extension = "h5";
  };

  virtual std::expected<std::optional<gui_file_work::ChosenFile>, std::string> askSavePath(const FileDialog& dialog) {
    (void)dialog;
    return std::unexpected(std::string("this platform has no file dialog yet"));
  }

  virtual std::expected<std::optional<std::filesystem::path>, std::string> askOpenPath(const FileDialog& dialog) {
    (void)dialog;
    return std::unexpected(std::string("this platform has no file dialog yet"));
  }

 private:
  virtual std::filesystem::path systemConfigDirectory() = 0;

  std::optional<std::filesystem::path> ownPreferencesFile_;
};

}
