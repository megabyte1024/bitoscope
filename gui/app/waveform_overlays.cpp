/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_overlays.h"

#include <capture_trim.h>
#include <channel_colors.h>
#include <dimension_layout.h>
#include <interaction.h>
#include <lane_layout.h>
#include <numbers_as_text.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

#include "measured_text.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gc = gui_capture;

namespace {

class ClipWithRuler {
 public:
  ClipWithRuler(const WaveformPlaces& places, float bottom) {
    constexpr bool kIntersectWithCurrentClipRect = false;
    ImGui::GetWindowDrawList()->PushClipRect(ImVec2(places.tracesLeft, places.rulerTop),
                                             ImVec2(places.tracesRight, bottom), kIntersectWithCurrentClipRect);
  }
  ~ClipWithRuler() { ImGui::GetWindowDrawList()->PopClipRect(); }
  ClipWithRuler(const ClipWithRuler&) = delete;
  ClipWithRuler& operator=(const ClipWithRuler&) = delete;
};

}

GuiApp::WaveformOverlays::WaveformOverlays(const WaveformFrame& frame, const LanesOnScreen& lanes, const TimeAxis& axis)
    : frame_(frame), lanes_(lanes), axis_(axis) {}

void GuiApp::WaveformOverlays::lineBelowFlag(float x, ImU32 color, float thickness) const {
  verticalLine(ImGui::GetWindowDrawList(), x, frame_.places.flagBottom + 0.5f, lanes_.bottom, color, thickness);
}

bool GuiApp::WaveformOverlays::inView(float x) const {
  return x >= frame_.places.tracesLeft - 1.0f && x <= frame_.places.tracesRight + 1.0f;
}

void GuiApp::WaveformOverlays::drawCursors() const {
  const SessionWaveform& waveform = frame_.waveform;
  if (!waveform.showCursors || !waveform.cursors) return;
  const float em = frame_.sizes.em;
  const ImU32 accent = frame_.colors.accent;
  const float x1 = axis_.x(waveform.cursors->first());
  const float x2 = axis_.x(waveform.cursors->second());
  ImDrawList* draw = ImGui::GetWindowDrawList();
  frame_.pixels.fill(draw, ImVec2((std::min)(x1, x2), lanes_.top), ImVec2((std::max)(x1, x2), lanes_.bottom),
                     withAlpha(accent, 0.10f));
  {
    const ClipWithRuler clip(frame_.places, lanes_.bottom);
    lineBelowFlag(x1, accent, frame_.pixels.lineWidth());
    lineBelowFlag(x2, accent, frame_.pixels.lineWidth());
  }
  if (const auto label = frame_.widthLabel(*waveform.cursors, axis_)) {
    const wv::FlagRect& rect = label->rect;
    draw->AddRectFilled(ImVec2(static_cast<float>(rect.minX), static_cast<float>(rect.minY)),
                        ImVec2(static_cast<float>(rect.maxX), static_cast<float>(rect.maxY)), accent, em * 0.25f);
    draw->AddText(ImVec2(static_cast<float>(rect.minX + em * 0.3), static_cast<float>(rect.minY + em * 0.1)),
                  IM_COL32(255, 255, 255, 255), label->text.c_str());
  }
}

void GuiApp::WaveformOverlays::drawMarkers() const {
  if (frame_.waveform.markers.empty()) return;
  const ImU32 color = color32(wv::markerColor(frame_.dark));
  const ClipWithRuler clip(frame_.places, lanes_.bottom);
  for (const wv::Marker& marker : frame_.waveform.markers.markers()) {
    const float x = axis_.x(marker.sample);
    if (inView(x)) {
      lineBelowFlag(x, color, frame_.pixels.lineWidth());
    }
  }
}

void GuiApp::WaveformOverlays::drawCurrentMatch() const {
  const auto match = currentMatchFlag(frame_.ui);
  if (!match) return;
  const float x = axis_.x(match->first);
  if (!inView(x)) return;
  const ClipWithRuler clip(frame_.places, lanes_.bottom);
  lineBelowFlag(x, ImGui::GetColorU32(triggerPointColor(frame_.dark)), frame_.pixels.lineWidth());
}

void GuiApp::WaveformOverlays::drawPointerLine(const TracesPointer& pointer) const {
  if (!frame_.app.prefs_.showPointerLine || !pointer.hovered || frame_.lanes.dragging || !ImGui::IsMousePosValid()) {
    return;
  }
  const float framebufferScale = frame_.pixels.framebufferScale();
  const float lineWidth = frame_.pixels.lineWidth();
  const float dotLength = 2.0f * lineWidth;
  const float x = std::floor(ImGui::GetIO().MousePos.x * framebufferScale) / framebufferScale;
  const ImU32 color = withAlpha(frame_.colors.text, 0.6f);
  const ClipWithRuler clip(frame_.places, lanes_.bottom);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (float y = frame_.places.flagBottom; y < lanes_.bottom; y += 2.0f * dotLength) {
    frame_.pixels.fill(draw, ImVec2(x, y), ImVec2(x + lineWidth, (std::min)(y + dotLength, lanes_.bottom)), color);
  }
}

void GuiApp::WaveformOverlays::drawTrim() const {
  const SessionWaveform& waveform = frame_.waveform;
  if (!waveform.trimPoint || *waveform.trimPoint > frame_.total) return;
  const WaveformPlaces& places = frame_.places;
  const float x = axis_.x(*waveform.trimPoint);
  const ImU32 deleteColor = ImGui::ColorConvertFloat4ToU32(errorTextColor(frame_.dark));
  const ClipWithRuler clip(places, lanes_.bottom);
  if (waveform.trimHovered) {
    const bool before = *waveform.trimHovered == gc::TrimSide::Before;
    frame_.pixels.fill(ImGui::GetWindowDrawList(), ImVec2(before ? places.tracesLeft : x, lanes_.top),
                       ImVec2(before ? x : places.tracesRight, lanes_.bottom), withAlpha(deleteColor, 0.18f));
  }
  lineBelowFlag(x, waveform.trimHovered ? deleteColor : frame_.colors.muted, 2.0f * frame_.pixels.lineWidth());
}

const wv::PlacedLane* GuiApp::WaveformOverlays::waveUnderPointer() const {
  const float y = ImGui::GetIO().MousePos.y;
  const wv::WaveBand& wave = frame_.sizes.wave;
  const auto lane = std::ranges::find_if(lanes_.shown, [&](const wv::PlacedLane& shown) {
    return shown.lane.key.kind == wv::LaneKind::Channel && y >= shown.visibleTop() && y < shown.visibleBottom() &&
           wv::waveHitAtY(y, shown.top, frame_.sizes.channelLane, wave.top, wave.bottom, 1).has_value();
  });
  return lane != lanes_.shown.end() ? &*lane : nullptr;
}

void GuiApp::WaveformOverlays::drawPulse(const TracesPointer& pointer) const {
  if (!pointer.resting) return;
  const wv::PlacedLane* lane = waveUnderPointer();
  if (lane == nullptr) return;
  const auto sample = wv::sampleUnderPixel(frame_.view(), pointer.x, frame_.total);
  if (!sample) return;
  if (const auto pulse = wv::measurePulse(frame_.source, axis_.columns(), lane->lane.source, *sample)) {
    const LaneClip clip(ImVec2(frame_.places.tracesLeft, lane->clipTop),
                        ImVec2(frame_.places.tracesRight, lane->clipBottom));
    drawDimensions(*pulse, lane->top);
  }
}

void GuiApp::WaveformOverlays::drawDimensions(const wv::PulseMeasurement& pulse, float laneTop) const {
  const float em = frame_.sizes.em;
  const ImU32 color = frame_.colors.text;
  const float waveTop = std::round(laneTop + frame_.sizes.wave.top);
  const float waveBottom = std::round(laneTop + frame_.sizes.wave.bottom);
  const float start = axis_.xOfColumn(pulse.startPixelX);
  const float mid = axis_.xOfColumn(pulse.midPixelX);
  const float end = axis_.xOfColumn(pulse.endPixelX);
  const wv::DimensionRows rows =
    wv::dimensionRows(waveTop, waveBottom, frame_.sizes.dimensionLabel, frame_.sizes.dimensionRowGap);
  const float highY = static_cast<float>(rows.highY);
  const float periodY = static_cast<float>(rows.periodY);
  const std::array<std::pair<float, wv::PulseEdge>, 3> edges{
    {{start, wv::PulseEdge::Start}, {mid, wv::PulseEdge::Mid}, {end, wv::PulseEdge::End}}};
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (const auto& [x, edge] : edges) {
    const wv::DimensionRowReach reach = wv::dimensionRowReach(edge);
    const float top = reach.high ? highY - em * 0.35f : waveTop;
    const float bottom = reach.period ? periodY + em * 0.35f : waveBottom;
    verticalLine(draw, x, top + 0.5f, bottom + 0.5f, withAlpha(color, 0.35f), 1.0f);
  }
  const auto dimension = [&](float from, float to, float y, const std::string& label) {
    dimensionLine(draw, from, to, y, color, label, frame_.pixels.lineWidth(), frame_.places.tracesLeft,
                  frame_.places.tracesRight);
  };
  dimension(start, mid, highY, measured_text::formatTimePs(pulse.pointerHalfPicoseconds));
  dimension(start, end, periodY, measured_text::formatTimePs(pulse.periodPicoseconds));
}

}
