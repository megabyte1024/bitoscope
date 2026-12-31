/*
 * SPDX-License-Identifier: MIT
 */

#include "assets.h"

#include <format>

#include "path_text.h"
#include "whole_file.h"

namespace bitoscope::gui {

using display_text::pathText;

namespace {

bool looksLikeFont(std::string_view file) {
  constexpr std::size_t kHeaderBytes = 12;
  constexpr std::string_view kTrueType{"\0\1\0\0", 4};
  if (file.size() < kHeaderBytes) {
    return false;
  }
  return file.starts_with(kTrueType) || file.starts_with("true") || file.starts_with("OTTO") || file.starts_with("ttcf");
}

}

std::string_view iconFileName(Icon icon) {
  switch (icon) {
  case Icon::About:
    return "about.svg";
  case Icon::ChannelsAll:
    return "channels_all.svg";
  case Icon::ChannelsConnected:
    return "channels_connected.svg";
  case Icon::ChannelsOne:
    return "channels_one.svg";
  case Icon::ChannelsPulses:
    return "channels_pulses.svg";
  case Icon::Cursors:
    return "cursors.svg";
  case Icon::Decoders:
    return "decoders.svg";
  case Icon::Device:
    return "device.svg";
  case Icon::Log:
    return "log.svg";
  case Icon::Open:
    return "open.svg";
  case Icon::Pin:
    return "pin.svg";
  case Icon::Properties:
    return "properties.svg";
  case Icon::Repeat:
    return "repeat.svg";
  case Icon::Save:
    return "save.svg";
  case Icon::Signal:
    return "signal.svg";
  case Icon::Start:
    return "start.svg";
  case Icon::Stop:
    return "stop.svg";
  case Icon::Theme:
    return "theme.svg";
  case Icon::Trigger:
    return "trigger.svg";
  case Icon::TriggerRising:
    return "trigger_rising.svg";
  case Icon::TriggerHigh:
    return "trigger_high.svg";
  case Icon::TriggerFalling:
    return "trigger_falling.svg";
  case Icon::TriggerLow:
    return "trigger_low.svg";
  case Icon::TriggerEdge:
    return "trigger_edge.svg";
  case Icon::Zoom1to1:
    return "zoom_1to1.svg";
  case Icon::ZoomFit:
    return "zoom_fit.svg";
  case Icon::ZoomIn:
    return "zoom_in.svg";
  case Icon::ZoomOut:
    return "zoom_out.svg";
  }
  return {};
}

IconAssets loadIcons(const std::filesystem::path& assetDir, std::uint32_t iconPixelSize,
                    svg_raster::Rgba8 iconColor) {
  IconAssets assets;
  assets.pixelSize = iconPixelSize;
  assets.color = iconColor;

  for (std::size_t i = 0; i < kIconCount; ++i) {
    const auto icon = static_cast<Icon>(i);
    const std::filesystem::path path = assetDir / "icons" / iconFileName(icon);
    auto svg = whole_file::wholeTextOrReason(path);
    if (!svg) {
      assets.problems.push_back(std::format("Icon not loaded: {}", svg.error()));
      continue;
    }
    auto image = svg_raster::rasterize(*svg, iconPixelSize, iconColor);
    if (!image) {
      assets.problems.push_back(std::format("Icon not drawn: {}: {}", pathText(path),
                                            svg_raster::describe(image.error())));
      continue;
    }
    assets.svg[i] = std::move(*svg);
    assets.images[i] = std::move(*image);
  }
  return assets;
}

FontAsset loadFontFile(const std::filesystem::path& fontPath, std::string_view label) {
  FontAsset asset;
  const auto file = whole_file::wholeTextOrReason(fontPath);
  if (!file) {
    asset.problem = std::format("Font not loaded: {}", file.error());
    return asset;
  }
  if (!looksLikeFont(*file)) {
    asset.problem =
      std::format("Font not loaded: {} is not TrueType or OpenType font", pathText(fontPath));
    return asset;
  }
  asset.bytes.assign(file->begin(), file->end());
  asset.label = std::string(label);
  return asset;
}

FontAsset loadFont(const std::filesystem::path& assetDir) {
  const std::filesystem::path fontPath = (assetDir / kFontFile).make_preferred();
  return loadFontFile(fontPath, "Google Sans Flex Text");
}

}
