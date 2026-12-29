/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <channel_colors.h>

#include <array>
#include <cstdint>
#include <string>

namespace bitoscope::gui {

ImU32 color32(waveform_view::Rgb8 color, float alpha = 1.0f);

std::array<float, 4> color4(waveform_view::Rgb8 color, float alpha = 1.0f);

ImU32 withAlpha(ImU32 color, float alpha);

waveform_view::Rgb8 rgb8(const ImVec4& color);

inline constexpr float kTooltipWrapEm = 30.0f;

inline constexpr float kHatchAlphaOnDark = 0.16f;
inline constexpr float kHatchAlphaOnLight = 0.12f;

void wrappedTooltip(const std::string& text, float em);

ImVec2 pixelCentre(float x, float y);

void verticalLine(ImDrawList* draw, float x, float top, float bottom, ImU32 color, float thickness);

class LaneClip {
 public:
  LaneClip(ImVec2 min, ImVec2 max) { ImGui::PushClipRect(min, max, true); }
  ~LaneClip() { ImGui::PopClipRect(); }
  LaneClip(const LaneClip&) = delete;
  LaneClip& operator=(const LaneClip&) = delete;
};

class PixelGrid {
 public:
  PixelGrid(float uiScale, float framebufferScale);

  float framebufferScale() const { return framebufferScale_; }
  float lineWidth() const { return lineWidth_; }
  std::uint32_t lineColumns() const;
  void fill(ImDrawList* draw, ImVec2 min, ImVec2 max, ImU32 color) const;

 private:
  float framebufferScale_;
  float lineWidth_;
};

ImRect markerFlagRect(float x, float top, const std::string& name, float em);

ImRect cursorFlagRect(float x, float top, float em);

void drawFlag(ImDrawList* draw, float x, float top, ImU32 color, const std::string& name, float em);

float dimensionLabelFrameHeight(float em);

void dimensionLine(ImDrawList* draw, float x0, float x1, float rowY, ImU32 color, const std::string& label,
                   float thickness, float viewLeft, float viewRight);

}
