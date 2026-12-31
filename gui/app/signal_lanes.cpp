/*
 * SPDX-License-Identifier: MIT
 */

#include "signal_lanes.h"

#include <color_choice.h>
#include <column_cache.h>
#include <dense_span.h>
#include <frame_probe.h>
#include <waveform_pixel.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gwf = gui_waveform_frame;

namespace {

wv::SignalStyle toWaveformViewStyle(gui_prefs::SignalStyle style) {
  return style == gui_prefs::SignalStyle::ChannelColors ? wv::SignalStyle::ChannelColors
                                                        : wv::SignalStyle::LevelColors;
}

bool isChannelOf(const wv::PlacedLane& lane, wv::LanePlacement placement) {
  return lane.lane.key.kind == wv::LaneKind::Channel && lane.placement == placement;
}

}

std::uint64_t regionView(std::uint64_t view, wv::LanePlacement placement) {
  switch (placement) {
  case wv::LanePlacement::Top:
    return view | (std::uint64_t{1} << 62);
  case wv::LanePlacement::Bottom:
    return view | (std::uint64_t{2} << 62);
  case wv::LanePlacement::Scroll:
    break;
  }
  return view;
}

std::uint64_t draggedView(std::uint64_t view) {
  return view | (std::uint64_t{3} << 62);
}

GuiApp::SignalLanes::SignalLanes(const WaveformFrame& frame) : frame_(frame), waveform_(frame.waveform) {}

void GuiApp::SignalLanes::updateColumns(const LanesOnScreen& lanes, const TimeAxis& axis) const {
  const gwf::ColumnUpdate made = waveform_.columns.update(
    frame_.source, wv::channelRowsToRender(lanes.shown, frame_.lanes.all, waveform_.laneDrag.dragged), axis.columns(),
    frame_.app.renderPool_.get(), frame_.pixels.lineColumns());
  for (const std::string& failure : made.laneFailures) {
    frame_.app.logger_.logf(log::LogLevel::error, "gui",
                            "Waveform lane failed, its channels drawn on this thread instead: {}", failure);
  }
  if (made.anyError) {
    for (std::uint32_t c = 0; c < made.errors.size(); ++c) {
      if (!made.errors[c].empty()) {
        frame_.app.logger_.logf(log::LogLevel::error, "gui", "Channel {} could not be drawn: {}", c, made.errors[c]);
      }
    }
  }
  if (made.rowsMade) {
    waveform_.passUploads.rowsMade();
  }
}

void GuiApp::SignalLanes::upload(std::uint64_t view) const {
  const std::uint32_t width = frame_.places.columnCount;
  const std::uint32_t rows = frame_.source.channelCount();
  if (waveform_.passUploads.needed(view, frame_.renderer->holds(view, width, rows))) {
    frame_.renderer->upload(view, width, rows, waveform_.columns.levels());
    waveform_.passUploads.uploaded(view);
  }
}

void GuiApp::SignalLanes::uploadColumns(const LanesOnScreen& lanes) const {
  if (frame_.renderer == nullptr) return;
  for (const wv::LanePlacement placement : kPlacements) {
    if (std::ranges::any_of(lanes.shown, [&](const wv::PlacedLane& lane) { return isChannelOf(lane, placement); })) {
      upload(regionView(waveform_.view, placement));
    }
  }
}

wv::LaneColors GuiApp::SignalLanes::colorsOf(std::uint32_t lane) const {
  return wv::laneColors(toWaveformViewStyle(frame_.app.prefs_.signalStyle), frame_.colorOf(lane), frame_.dark);
}

WaveformRenderer::Lane GuiApp::SignalLanes::passLane(std::uint32_t channel, float laneTop) const {
  const wv::LaneColors colors = colorsOf(channel);
  WaveformRenderer::Lane lane;
  lane.top = std::round(laneTop + frame_.sizes.wave.top);
  lane.bottom = std::round(laneTop + frame_.sizes.wave.bottom);
  lane.row = channel;
  lane.highColor = color4(colors.high);
  lane.lowColor = color4(colors.low);
  lane.edgeColor = color4(colors.edge);
  lane.needsOutline = colors.outline;
  lane.outlineColor = color4(colors.outlineColor);
  lane.fillColor = colors.fill ? color4(colors.fill->color, colors.fill->alpha / 255.0f) : std::array<float, 4>{};
  return lane;
}

void GuiApp::SignalLanes::draw(const LanesOnScreen& lanes, const TimeAxis& axis) const {
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const WaveformPlaces& places = frame_.places;
  std::vector<ChannelLane> channels;
  for (const wv::LanePlacement placement : kPlacements) {
    for (const wv::PlacedLane& lane : lanes.shown) {
      if (isChannelOf(lane, placement)) channels.push_back({lane, passLane(lane.lane.source, lane.top)});
    }
  }
  for (const wv::LanePlacement placement : kPlacements) {
    drawPass(channels, placement);
  }
  if (frame_.renderer == nullptr) {
    draw->AddText(ImVec2(places.tracesLeft + frame_.sizes.em, lanes.top + frame_.sizes.em), frame_.colors.muted,
                  tr("Traces cannot be drawn: this platform has no waveform pass yet."));
  }
  if (frame_.total == 0) {
    drawNoSamples(lanes);
  }
  for (const ChannelLane& channel : channels) {
    draw->PushClipRect(ImVec2(places.tracesLeft, channel.place.clipTop),
                       ImVec2(places.tracesRight, channel.place.clipBottom), true);
    drawDenseSpans(channel.pass, axis);
    drawDots(channel.pass, axis);
    draw->PopClipRect();
  }
}

void GuiApp::SignalLanes::drawPass(std::span<const ChannelLane> channels, wv::LanePlacement placement) const {
  if (frame_.renderer == nullptr) return;
  std::vector<WaveformRenderer::Lane> pass;
  const wv::PlacedLane* first = nullptr;
  for (const ChannelLane& channel : channels) {
    if (channel.place.placement != placement) continue;
    if (first == nullptr) first = &channel.place;
    pass.push_back(channel.pass);
  }
  if (first == nullptr) return;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(frame_.places.tracesLeft, first->clipTop),
                     ImVec2(frame_.places.tracesRight, first->clipBottom), true);
  frame_.renderer->draw(draw, regionView(waveform_.view, placement), frame_.places.tracesLeft, pass,
                        frame_.pixels.lineWidth());
  draw->PopClipRect();
}

void GuiApp::SignalLanes::drawDragged(std::uint32_t lane, float top, float bottom,
                                      const TimeAxis& axis) const {
  if (frame_.renderer == nullptr) return;
  const std::uint64_t view = draggedView(waveform_.view);
  {
    BITOSCOPE_DRAW_PART(uploadPart, frame_.app.frameProbe_, Upload);
    upload(view);
  }
  const std::array<WaveformRenderer::Lane, 1> pass{passLane(lane, top)};
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(frame_.places.tracesLeft, top), ImVec2(frame_.places.tracesRight, bottom), true);
  frame_.renderer->draw(draw, view, frame_.places.tracesLeft, pass, frame_.pixels.lineWidth());
  drawDenseSpans(pass.front(), axis);
  draw->PopClipRect();
}

void GuiApp::SignalLanes::drawNoSamples(const LanesOnScreen& lanes) const {
  const float em = frame_.sizes.em;
  const WaveformPlaces& places = frame_.places;
  const bool noted = !frame_.live && !waveform_.note.empty();
  const std::string text = frame_.live ? std::string(tr("Waiting for samples..."))
                           : noted     ? waveform_.note
                                       : std::string(tr("No capture yet: press Start"));
  const float wrap = (std::max)(em * 8.0f, places.tracesWidth - em * 2.0f);
  const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
  const float areaTop = lanes.top + static_cast<float>(frame_.lanes.regions.scrollTop);
  const float areaBottom =
    lanes.top + static_cast<float>(frame_.lanes.regions.scrollTop + frame_.lanes.regions.scrollHeight);
  const ImVec2 at(places.tracesLeft + (std::max)(em, (places.tracesWidth - size.x) * 0.5f),
                  areaTop + (std::max)(em, ((areaBottom - areaTop) - size.y) * 0.5f));
  const ImU32 color =
    noted && waveform_.noteIsProblem ? ImGui::GetColorU32(errorTextColor(frame_.dark)) : frame_.colors.muted;
  ImGui::GetWindowDrawList()->AddText(nullptr, 0.0f, at, color, text.c_str(), nullptr, wrap);
}

void GuiApp::SignalLanes::drawDenseSpans(const WaveformRenderer::Lane& lane, const TimeAxis& axis) const {
  const auto& spans = waveform_.columns.spans();
  if (lane.row >= spans.size() || spans[lane.row].empty()) {
    return;
  }
  const ImU32 color = color32(colorsOf(lane.row).edge);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (const wv::DenseSpan& span : spans[lane.row]) {
    const wv::DenseSpanPaint paint = wv::denseSpanPaint(span, frame_.places.columnCount);
    for (std::size_t part = 0; part < paint.count; ++part) {
      const wv::DenseSpanInk& ink = paint.parts[part];
      const float left = axis.xOfColumn(static_cast<double>(ink.firstColumn));
      const float right = axis.xOfColumn(static_cast<double>(ink.lastColumn) + 1.0);
      frame_.pixels.fill(draw, ImVec2(left, lane.top), ImVec2(right, lane.bottom), color);
    }
  }
}

void GuiApp::SignalLanes::drawDots(const WaveformRenderer::Lane& lane, const TimeAxis& axis) const {
  const float framebufferScale = frame_.pixels.framebufferScale();
  const float lineWidth = frame_.pixels.lineWidth();
  const wv::LaneColors colors = colorsOf(lane.row);
  const ImU32 dotColor = color32(colors.dot);
  const ImU32 ringColor = color32(colors.outlineColor);
  const float baseRadius = (std::max)(1.5f, 2.0f * frame_.scale);
  const wv::DotGeometry geometry =
    wv::dotGeometry(colors.outline, baseRadius, lineWidth * 0.5f, 1.0f / framebufferScale);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (const double column : waveform_.columns.dots()[lane.row]) {
    const double at = std::floor(axis.columns().pixelToSample(column));
    if (at < 0.0 || at >= static_cast<double>(frame_.total)) {
      continue;
    }
    const bool high = frame_.source.level(lane.row, static_cast<std::uint64_t>(at));
    const wv::PixelLevel level = high ? wv::PixelLevel::High : wv::PixelLevel::Low;
    const float y = wv::overlayLineY(level, colors.outline, lane.top, lane.bottom, lineWidth, framebufferScale);
    const ImVec2 center(axis.xOfColumn(column), y);
    if (geometry.ring) {
      draw->AddCircleFilled(center, geometry.outerRadius, ringColor);
      draw->AddCircleFilled(center, geometry.innerRadius, dotColor);
    } else {
      draw->AddCircleFilled(center, geometry.outerRadius, dotColor);
    }
  }
}

}
