/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_shapes.h"

#include <dimension_layout.h>
#include <flag.h>
#include <viewport.h>
#include <waveform_pixel.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;

namespace {

constexpr float kDimensionLabelPadXEm = 0.3f;
constexpr float kDimensionLabelPadYEm = 0.15f;

ImRect toImRect(const wv::FlagRect& r) {
  return ImRect(ImVec2(static_cast<float>(r.minX), static_cast<float>(r.minY)),
               ImVec2(static_cast<float>(r.maxX), static_cast<float>(r.maxY)));
}

ImVec2 cursorFlagSize() { return ImGui::CalcTextSize("0"); }

}

ImU32 color32(wv::Rgb8 c, float alpha) {
  return IM_COL32(c.r, c.g, c.b, static_cast<int>(std::lround(alpha * 255.0f)));
}

std::array<float, 4> color4(wv::Rgb8 c, float alpha) {
  return {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, alpha};
}

ImU32 withAlpha(ImU32 color, float alpha) {
  ImVec4 c = ImGui::ColorConvertU32ToFloat4(color);
  c.w = alpha;
  return ImGui::ColorConvertFloat4ToU32(c);
}

wv::Rgb8 rgb8(const ImVec4& color) {
  const auto byte = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
  return {byte(color.x), byte(color.y), byte(color.z)};
}

void wrappedTooltip(const std::string& text, float em) {
  ImGui::BeginTooltip();
  ImGui::PushTextWrapPos(em * kTooltipWrapEm);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

ImVec2 pixelCentre(float x, float y) { return ImVec2(x + 0.5f, y + 0.5f); }

void verticalLine(ImDrawList* draw, float x, float top, float bottom, ImU32 color, float thickness) {
  draw->AddLine(ImVec2(x, top), ImVec2(x, bottom), color, thickness);
}

PixelGrid::PixelGrid(float uiScale, float framebufferScale)
    : framebufferScale_(framebufferScale),
      lineWidth_((std::max)(1.0f, std::round(uiScale * framebufferScale)) / framebufferScale) {}

std::uint32_t PixelGrid::lineColumns() const {
  return static_cast<std::uint32_t>(std::lround(lineWidth_ * framebufferScale_));
}

void PixelGrid::fill(ImDrawList* draw, ImVec2 min, ImVec2 max, ImU32 color) const {
  const auto snapToPixelEdge = [this](float v) { return static_cast<float>(wv::filledEdge(v, framebufferScale_)); };
  draw->AddRectFilled(ImVec2(snapToPixelEdge(min.x), snapToPixelEdge(min.y)),
                      ImVec2(snapToPixelEdge(max.x), snapToPixelEdge(max.y)), color);
}

ImRect markerFlagRect(float x, float top, const std::string& name, float em) {
  const ImVec2 size = ImGui::CalcTextSize(name.c_str());
  return toImRect(wv::flagRect(x, top, size.x, size.y, em));
}

ImRect cursorFlagRect(float x, float top, float em) {
  const ImVec2 one = cursorFlagSize();
  return toImRect(wv::flagRectFor(x, top, false, {}, {one.x, one.y}, em));
}

void drawFlag(ImDrawList* draw, float x, float top, ImU32 color, const std::string& name, float em) {
  const ImVec2 label = ImGui::CalcTextSize(name.c_str());
  const ImVec2 one = cursorFlagSize();
  const ImRect rect = toImRect(
    wv::flagRectFor(x, top, !name.empty(), {label.x, label.y}, {one.x, one.y}, em));
  draw->AddRectFilled(rect.Min, rect.Max, color, em * 0.15f);
  if (!name.empty()) {
    const wv::FlagTextPos pos = wv::flagTextPosition(
      wv::FlagRect{rect.Min.x, rect.Min.y, rect.Max.x, rect.Max.y}, label.x, label.y);
    draw->AddText(ImVec2(static_cast<float>(pos.x), static_cast<float>(pos.y)), IM_COL32(255, 255, 255, 255),
                 name.c_str());
  }
}

float dimensionLabelFrameHeight(float em) {
  return ImGui::GetTextLineHeight() + kDimensionLabelPadYEm * em * 2.0f;
}

void dimensionLine(ImDrawList* draw, float x0, float x1, float rowY, ImU32 color, const std::string& label,
                   float thickness, float viewLeft, float viewRight) {
  const float y = static_cast<float>(wv::dimensionRowY(rowY));
  const float arrowApexY = y + 0.5f;
  const ImGuiStyle& style = ImGui::GetStyle();
  const float em = ImGui::GetFontSize();
  const float tick = em * 0.35f;
  const float arrowLength = em * 0.5f;
  const float arrowWidth = em * 0.3f;
  const float gap = em * 0.3f;

  const float labelPadX = kDimensionLabelPadXEm * em;
  const float labelPadY = kDimensionLabelPadYEm * em;
  const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
  const float labelWidth = textSize.x + labelPadX * 2.0f;
  const float labelHeight = textSize.y + labelPadY * 2.0f;

  const wv::DimensionLayout layout =
    wv::layoutDimension(x0, x1, labelWidth, arrowLength, gap, viewLeft, viewRight);

  const float lo = (std::min)(x0, x1);
  const float hi = (std::max)(x0, x1);

  draw->AddLine(ImVec2(lo, arrowApexY), ImVec2(hi, arrowApexY), color, thickness);
  draw->AddLine(ImVec2(x0, arrowApexY - tick), ImVec2(x0, arrowApexY + tick), color, thickness);
  draw->AddLine(ImVec2(x1, arrowApexY - tick), ImVec2(x1, arrowApexY + tick), color, thickness);

  const int lengthPx = (std::max)(1, static_cast<int>(std::lround(arrowLength)));
  const int widthPx = wv::oddPixelWidth(arrowWidth);
  const auto directionOf = [](double tipX, double tailX) { return tailX >= tipX ? 1 : -1; };
  const wv::ArrowTriangle leftArrow = wv::arrowTriangle(
    layout.leftArrowEnd, y, directionOf(layout.leftArrowEnd, layout.leftArrowStart), lengthPx, widthPx);
  const wv::ArrowTriangle rightArrow = wv::arrowTriangle(
    layout.rightArrowEnd, y, directionOf(layout.rightArrowEnd, layout.rightArrowStart), lengthPx, widthPx);

  if (!layout.arrowsOutward) {
    draw->AddLine(ImVec2(lo, arrowApexY), ImVec2(static_cast<float>(leftArrow.baseX), arrowApexY), color, thickness);
    draw->AddLine(ImVec2(hi, arrowApexY), ImVec2(static_cast<float>(rightArrow.baseX), arrowApexY), color, thickness);
  }

  const auto drawArrow = [&](const wv::ArrowTriangle& tri) {
    const auto v = wv::arrowVertices(tri);
    draw->AddTriangleFilled(ImVec2(static_cast<float>(v[0].x), static_cast<float>(v[0].y)),
                            ImVec2(static_cast<float>(v[1].x), static_cast<float>(v[1].y)),
                            ImVec2(static_cast<float>(v[2].x), static_cast<float>(v[2].y)), color);
  };
  drawArrow(leftArrow);
  drawArrow(rightArrow);

  const ImVec2 frameMin(static_cast<float>(layout.labelX), y - labelHeight * 0.5f);
  const ImVec2 frameMax(frameMin.x + labelWidth, frameMin.y + labelHeight);
  const ImU32 popupBg = ImGui::GetColorU32(ImGuiCol_PopupBg);
  const ImU32 border = ImGui::GetColorU32(ImGuiCol_Border);
  draw->AddRectFilled(frameMin, frameMax, popupBg, style.PopupRounding);
  if (style.PopupBorderSize > 0.0f) {
    addEdgeCentredOutline(draw, frameMin, frameMax, border, style.PopupRounding, style.PopupBorderSize);
  }
  draw->AddText(ImVec2(frameMin.x + labelPadX, y - textSize.y * 0.5f), color, label.c_str());
}

}
