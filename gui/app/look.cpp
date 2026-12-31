/*
 * SPDX-License-Identifier: MIT
 */

#include "look.h"

#include <imgui_internal.h>

#include <icon_size.h>
#include <zoom_level.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <expected>
#include <format>
#include <memory>
#include <utility>
#include <vector>

#include "path_text.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

using display_text::pathText;

namespace {

using Then = gui_file_work::FileWorker::Then;

constexpr float kIconSizeBase = 20.0f;

std::vector<std::string> iconNames() {
  std::vector<std::string> names;
  for (std::size_t i = 0; i < kIconCount; ++i) {
    names.emplace_back(iconFileName(static_cast<Icon>(i)));
  }
  return names;
}

gui_icons::TextureCallbacks texturesOf(PlatformServices& platform) {
  return {[&platform](const svg_raster::RgbaImage& image) -> std::expected<gui_icons::TextureHandle, std::string> {
            auto texture = platform.createTexture(image.width, image.height, image.pixels);
            if (!texture) {
              return std::unexpected(texture.error());
            }
            return static_cast<gui_icons::TextureHandle>(*texture);
          },
          [&platform](gui_icons::TextureHandle texture) {
            platform.destroyTexture(static_cast<ImTextureID>(texture));
          }};
}

FontAsset loadFontChoice(PlatformServices& platform, const std::filesystem::path& assetDirectory,
                         gui_prefs::FontChoice choice) {
  if (choice == gui_prefs::FontChoice::GoogleSansFlex) {
    return bitoscope::gui::loadFont(assetDirectory);
  }
  const std::optional<std::filesystem::path> systemFont = platform.systemFontFile();
  if (!systemFont) {
    FontAsset fallback = bitoscope::gui::loadFont(assetDirectory);
    fallback.problem = "System font: not found; using Google Sans Flex instead";
    return fallback;
  }
  FontAsset asset = loadFontFile(*systemFont, std::format("System ({})", pathText(systemFont->filename())));
  if (!asset.bytes.empty()) {
    return asset;
  }
  FontAsset fallback = bitoscope::gui::loadFont(assetDirectory);
  fallback.problem = std::format("{}; using Google Sans Flex instead", asset.problem.value_or("System font: not loaded"));
  return fallback;
}

ImVec4 selectedButtonFill() { return ImGui::GetStyleColorVec4(ImGuiCol_Header); }

}

Look::Look(PlatformServices& platform, log::Logger& logger, gui_file_work::FileWorker& files,
           const gui_prefs::Preferences& preferences)
    : platform_(platform),
      logger_(logger),
      files_(files),
      preferences_(preferences),
      icons_(iconNames(), texturesOf(platform)) {}

void Look::start(float dpiScale) {
  dpiScale_ = dpiScale;
  systemDark_ = platform_.systemUsesDarkTheme();
  applyStyle();
}

void Look::loadIcons(const std::filesystem::path& assetDirectory) {
  assetDirectory_ = assetDirectory;
  const IconAssets loaded = bitoscope::gui::loadIcons(assetDirectory, iconPixels(), iconColor());
  for (const std::string& problem : loaded.problems) {
    logger_.log(log::LogLevel::error, "gui", problem);
  }
  icons_.setSources(std::vector<std::string>(loaded.svg.begin(), loaded.svg.end()));
  for (std::size_t i = 0; i < kIconCount; ++i) {
    if (loaded.images[i]) {
      icons_.adopt(i, loaded.pixelSize, loaded.color, *loaded.images[i]);
    }
  }
}

void Look::loadFont() {
  files_.read([this, asked = ++fontAsked_, &platform = platform_, assetDirectory = assetDirectory_,
               choice = preferences_.fontChoice]() -> Then {
    const auto font = std::make_shared<const FontAsset>(loadFontChoice(platform, assetDirectory, choice));
    return [this, asked, font] {
      if (asked != fontAsked_) {
        return;
      }
      if (font->problem) {
        logger_.log(font->bytes.empty() ? log::LogLevel::error : log::LogLevel::warning, "gui", *font->problem);
      }
      if (!font->bytes.empty()) {
        installFont(*font);
      }
    };
  });
}

void Look::installFont(const FontAsset& font) {
  ImGuiIO& io = ImGui::GetIO();
  const std::vector<std::uint8_t>& ttf = font.bytes;
  void* data = IM_ALLOC(ttf.size());
  std::memcpy(data, ttf.data(), ttf.size());
  ImFontConfig config;
  config.FontDataOwnedByAtlas = true;
  std::snprintf(config.Name, sizeof(config.Name), "%s", font.label.c_str());
  const bool assertOnError = io.ConfigErrorRecoveryEnableAssert;
  io.ConfigErrorRecoveryEnableAssert = false;
  ImFont* loaded = io.Fonts->AddFontFromMemoryTTF(data, static_cast<int>(ttf.size()), kFontSizeBase, &config);
  io.ConfigErrorRecoveryEnableAssert = assertOnError;
  if (loaded == nullptr) {
    logger_.logf(log::LogLevel::error, "gui", "Font not loaded: Dear ImGui could not parse {}; keeping current font",
                 font.label);
    return;
  }
  ImFontConfig mergeConfig;
  mergeConfig.MergeMode = true;
  mergeConfig.SizePixels = kFontSizeBase;
  io.Fonts->AddFontDefaultVector(&mergeConfig);
  io.FontDefault = loaded;
  if (installedFont_ != nullptr) {
    io.Fonts->RemoveFont(installedFont_);
  }
  installedFont_ = loaded;
  ++fontSerial_;
  logger_.logf(log::LogLevel::info, "gui", "Font: {}", font.label);
}

void Look::setDpiScale(float dpiScale) {
  if (dpiScale != dpiScale_) {
    dpiScale_ = dpiScale;
    styleIsOld_ = true;
  }
}

void Look::systemThemeChanged() {
  const bool nowDark = platform_.systemUsesDarkTheme();
  if (nowDark == systemDark_) {
    return;
  }
  systemDark_ = nowDark;
  logger_.logf(log::LogLevel::info, "gui", "System theme is now {}", nowDark ? "dark" : "light");
  if (preferences_.themeMode == gui_prefs::ThemeMode::System) {
    styleIsOld_ = true;
  }
}

void Look::refresh() {
  if (styleIsOld_) {
    applyStyle();
  }
}

void Look::applyStyle() {
  ImGui::GetStyle() = makeStyle(dark(), scale());
  platform_.setWindowFrameDark(dark());
  icons_.clear();
  styleIsOld_ = false;
}

void Look::logProblems() {
  for (const std::string& problem : icons_.takeProblems()) {
    logger_.log(log::LogLevel::error, "gui", problem);
  }
}

bool Look::dark() const {
  return gui_prefs::resolveTheme(preferences_.themeMode, systemDark_) == gui_prefs::Theme::Dark;
}

float Look::scale() const { return dpiScale_ * gui_prefs::zoomFactor(preferences_.zoomPercent); }

std::uint32_t Look::iconPixels() const { return static_cast<std::uint32_t>(std::lround(kIconSizeBase * scale())); }

float Look::iconButtonWidth() const {
  return static_cast<float>(iconPixels()) + ImGui::GetStyle().FramePadding.x * 2.0f;
}

svg_raster::Rgba8 Look::iconColor() const {
  const ImVec4& c = ImGui::GetStyle().Colors[ImGuiCol_Text];
  const auto channel = [](float v) { return static_cast<std::uint8_t>(std::lround(v * 255.0f)); };
  return {channel(c.x), channel(c.y), channel(c.z), channel(c.w)};
}

gui_icons::TextureHandle Look::iconTexture(Icon icon, std::uint32_t layoutPixels) {
  const std::uint32_t pixels = gui_icons::iconRasterPixels(layoutPixels, ImGui::GetIO().DisplayFramebufferScale.x);
  return icons_.get(static_cast<std::size_t>(icon), pixels, iconColor());
}

bool Look::iconButton(const char* id, Icon icon, const char* tip, bool mirrored, bool selected) {
  return iconButtonSized(id, icon, iconPixels(), tip, mirrored, selected);
}

bool Look::iconButtonSized(const char* id, Icon icon, std::uint32_t pixels, const char* tip, bool mirrored,
                           bool selected) {
  const float edge = static_cast<float>(pixels);
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Button, selectedButtonFill());
  }
  const auto texture = iconTexture(icon, pixels);
  bool pressed = false;
  if (texture != gui_icons::kNoTexture) {
    const ImVec2 uv0 = mirrored ? ImVec2(1, 0) : ImVec2(0, 0);
    const ImVec2 uv1 = mirrored ? ImVec2(0, 1) : ImVec2(1, 1);
    pressed = ImGui::ImageButton(id, ImTextureRef(static_cast<ImTextureID>(texture)), ImVec2(edge, edge), uv0, uv1);
  } else {
    const ImVec2 padding = ImGui::GetStyle().FramePadding;
    ImGui::PushID(id);
    pressed = ImGui::Button("?", ImVec2(edge + 2 * padding.x, edge + 2 * padding.y));
    ImGui::PopID();
  }
  if (selected) {
    ImGui::PopStyleColor();
  }
  tooltip(tip);
  return pressed;
}

bool Look::iconTextButton(const char* id, Icon icon, const std::string& label, const IconTextLook& look) {
  const std::uint32_t size = look.iconPixels.value_or(iconPixels());
  const float edge = static_cast<float>(size);
  const ImGuiStyle& style = ImGui::GetStyle();
  const char* const labelEnd = label.data() + label.size();
  const ImVec2 text = ImGui::CalcTextSize(label.data(), labelEnd);
  const float textWidth = look.alwaysWidest ? look.widestText : (std::min)(text.x, look.widestText);
  const ImVec2 button(style.FramePadding.x * 2 + edge + style.ItemInnerSpacing.x + textWidth,
                      style.FramePadding.y * 2 + (std::max)(edge, text.y));
  if (look.selected) ImGui::PushStyleColor(ImGuiCol_Button, selectedButtonFill());
  ImGui::PushID(id);
  const bool pressed = ImGui::Button("##button", button);
  ImGui::PopID();
  if (look.selected) ImGui::PopStyleColor();
  const ImVec2 at = ImGui::GetItemRectMin();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const auto texture = iconTexture(icon, size);
  const float iconTop = at.y + (button.y - edge) * 0.5f;
  const float iconLeft = at.x + style.FramePadding.x;
  if (texture != gui_icons::kNoTexture) {
    draw->AddImage(ImTextureRef(static_cast<ImTextureID>(texture)), ImVec2(iconLeft, iconTop),
                   ImVec2(iconLeft + edge, iconTop + edge), ImVec2(0, 0), ImVec2(1, 1),
                   ImGui::GetColorU32(ImVec4(1, 1, 1, 1)));
  }
  const ImVec2 textAt(iconLeft + edge + style.ItemInnerSpacing.x, at.y + (button.y - text.y) * 0.5f);
  const ImVec2 textEnd(textAt.x + textWidth, textAt.y + text.y);
  if (look.dimmed) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  if (textWidth < text.x) {
    ImGui::RenderTextEllipsis(draw, textAt, textEnd, textEnd.x, label.data(), labelEnd, &text);
  } else {
    draw->AddText(textAt, ImGui::GetColorU32(ImGuiCol_Text), label.data(), labelEnd);
  }
  if (look.dimmed) ImGui::PopStyleColor();
  return pressed;
}

}
