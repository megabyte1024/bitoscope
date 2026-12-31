/*
 * SPDX-License-Identifier: MIT
 */

#include "lane_dragging.h"

#include <color_choice.h>
#include <lane_regions.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;

GuiApp::LaneDragging::LaneDragging(const WaveformFrame& frame, const LanesOnScreen& lanes)
    : frame_(frame),
      lanes_(lanes),
      waveform_(frame.waveform),
      pointerY_(static_cast<double>(ImGui::GetIO().MousePos.y - lanes.top)),
      place_(frame.lanes.dragging
               ? wv::draggedLanePlace(frame.lanes.all, *waveform_.laneDrag.dragged, pointerY_,
                                      static_cast<double>(waveform_.laneDrag.grabOffset),
                                      static_cast<double>(frame.places.lanesHeight))
               : std::nullopt) {}

wv::BracketLane GuiApp::LaneDragging::bracketLaneOf(wv::LaneKey key, float anchor, const wv::BracketRect& clip) const {
  if (place_ && key == *waveform_.laneDrag.dragged) {
    return wv::draggedBracketLane(static_cast<double>(lanes_.top) + place_->top, place_->height,
                                  static_cast<double>(anchor), clip);
  }
  for (const wv::PlacedLane& lane : lanes_.placed) {
    if (lane.lane.key == key) {
      return wv::BracketLane{true, static_cast<double>(lane.top), lane.lane.height, static_cast<double>(anchor),
                             static_cast<double>(lane.clipTop), static_cast<double>(lane.clipBottom)};
    }
  }
  return wv::BracketLane{false};
}

void GuiApp::LaneDragging::drawBrackets() const {
  const WaveformPlaces& places = frame_.places;
  if (places.gutterLeft >= places.namesLeft) return;
  const LaneSizes& sizes = frame_.sizes;
  const wv::BracketGutter gutter{static_cast<double>(places.gutterLeft), static_cast<double>(places.namesLeft),
                                 static_cast<double>(sizes.bracketStep)};
  const wv::BracketRect clip{gutter.left, static_cast<double>(lanes_.top), gutter.right,
                             static_cast<double>(lanes_.bottom)};
  const float channelAnchor = (sizes.channelLane - sizes.header) * 0.5f + sizes.em * 0.5f;
  const float decoderAnchor = sizes.decoderRow * 0.5f;
  const float thickness = 2.0f * frame_.pixels.lineWidth();
  const float framebufferScale = frame_.pixels.framebufferScale();
  const auto snap = [&](float v) { return std::round(v * framebufferScale) / framebufferScale; };
  const auto laneOf = [&](wv::LaneKind kind, std::size_t index) {
    return bracketLaneOf(wv::LaneKey{kind, static_cast<std::uint32_t>(index)},
                         kind == wv::LaneKind::Channel ? channelAnchor : decoderAnchor, clip);
  };
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(places.gutterLeft, lanes_.top), ImVec2(places.namesLeft, lanes_.bottom), false);
  for (std::size_t d = 0; d < frame_.decoderReads.size(); ++d) {
    if (!frame_.bracketSlots[d]) continue;
    std::vector<wv::BracketLane> reads;
    for (const std::uint32_t device : frame_.decoderReads[d].channels) {
      reads.push_back(laneOf(wv::LaneKind::Channel, device));
    }
    for (const std::size_t lower : frame_.decoderReads[d].decoders) {
      reads.push_back(laneOf(wv::LaneKind::Decoder, lower));
    }
    const std::optional<wv::ColorChoice>& choice = frame_.ui.decoders[d].color();
    const ImU32 ink = choice ? color32(wv::outlineColorFor(*choice, frame_.dark)) : frame_.colors.text;
    for (const wv::BracketSegment& segment :
         wv::bracketSegments(laneOf(wv::LaneKind::Decoder, d), reads, *frame_.bracketSlots[d], gutter, clip)) {
      const float half = thickness * 0.5f;
      const bool vertical = segment.kind == wv::BracketSegmentKind::Span;
      const float left = snap(static_cast<float>(segment.x0) - half);
      const float top = snap(static_cast<float>(segment.y0) - half);
      const ImVec2 max(vertical ? left + thickness : static_cast<float>(segment.x1),
                       vertical ? snap(static_cast<float>(segment.y1) + half) : top + thickness);
      frame_.pixels.fill(draw, ImVec2(left, top), max, ink);
    }
  }
  draw->PopClipRect();
}

void GuiApp::LaneDragging::dragOrDrop(LaneHeaders& headers, DecoderLanes& decoders, const SignalLanes& signals,
                                      const TimeAxis& axis) {
  if (!waveform_.laneDrag.dragged) return;
  ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
  const wv::LaneDisplay& resting = frame_.lanes.withoutDragged;
  const auto dropHeights = [&](wv::LanePlacement placement) {
    return wv::dropHeights(resting, placement, frame_.sizes.lanePad);
  };
  const wv::DropTarget target =
    wv::dropTarget(pointerY_, frame_.lanes.regions, dropHeights(wv::LanePlacement::Top),
                   dropHeights(wv::LanePlacement::Scroll), dropHeights(wv::LanePlacement::Bottom),
                   static_cast<double>(lanes_.scroll));
  switch (wv::laneDragStep(ImGui::IsMouseDown(ImGuiMouseButton_Left), ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
  case wv::LaneDragStep::Cancel:
    end();
    waveform_.laneDrag.candidate.reset();
    return;
  case wv::LaneDragStep::Drop:
    if (ImGui::IsMousePosValid()) {
      frame_.app.applyLaneAction(frame_.ui, wv::dropLane(frame_.ui.laneOrder, *waveform_.laneDrag.dragged,
                                                         target.placement, target.index,
                                                         resting.lanesOf(target.placement)));
    }
    end();
    return;
  default:
    break;
  }
  const WaveformPlaces& places = frame_.places;
  const wv::LaneRegions3& regions = frame_.lanes.regions;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(places.namesLeft, lanes_.top), ImVec2(places.tracesRight, lanes_.bottom), false);
  drawDropZone(wv::LanePlacement::Top, regions.topTop, regions.topHeight, tr("Pin to top"));
  drawDropZone(wv::LanePlacement::Bottom, regions.bottomTop, regions.bottomHeight, tr("Pin to bottom"));
  if (const wv::DisplayedLane* lane = draggedLane(); lane != nullptr && place_) {
    drawDraggedLane(*lane, headers, decoders, signals, axis);
  }
  drawInsertionLine(target.insertionLineY);
  draw->PopClipRect();
  scrollAtEdge();
}

void GuiApp::LaneDragging::end() {
  if (frame_.renderer != nullptr) {
    frame_.renderer->release(draggedView(waveform_.view));
  }
  waveform_.laneDrag.dragged.reset();
}

void GuiApp::LaneDragging::drawDropZone(wv::LanePlacement placement, double top, double height,
                                        const char* label) const {
  if (height <= 0.0 || !frame_.lanes.withoutDragged.lanesOf(placement).empty()) {
    return;
  }
  const ImVec2 min(frame_.places.namesLeft, lanes_.top + static_cast<float>(top));
  const ImVec2 max(frame_.places.tracesRight, lanes_.top + static_cast<float>(top + height));
  ImDrawList* draw = ImGui::GetWindowDrawList();
  frame_.pixels.fill(draw, min, max, withAlpha(frame_.colors.accent, 0.08f));
  const ImVec2 size = ImGui::CalcTextSize(label);
  draw->AddText(ImVec2(min.x + ImGui::GetStyle().ItemSpacing.x, min.y + ((max.y - min.y) - size.y) * 0.5f),
                frame_.colors.muted, label);
}

const wv::DisplayedLane* GuiApp::LaneDragging::draggedLane() const {
  for (const wv::LanePlacement placement : kPlacements) {
    for (const wv::DisplayedLane& lane : frame_.lanes.all.lanesOf(placement)) {
      if (lane.key == *waveform_.laneDrag.dragged) return &lane;
    }
  }
  return nullptr;
}

void GuiApp::LaneDragging::drawDraggedLane(const wv::DisplayedLane& lane, LaneHeaders& headers, DecoderLanes& decoders,
                                           const SignalLanes& signals, const TimeAxis& axis) const {
  const WaveformPlaces& places = frame_.places;
  const PixelGrid& pixels = frame_.pixels;
  const float top = lanes_.top + static_cast<float>(place_->top);
  const float bottom = top + static_cast<float>(place_->height);
  const float edge = (std::max)(1.0f, std::round(frame_.scale));
  const float shadow = edge * 2.0f;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  pixels.fill(draw, ImVec2(places.namesLeft + shadow, top + shadow),
              ImVec2(places.tracesRight + shadow, bottom + shadow), IM_COL32(0, 0, 0, 40));
  pixels.fill(draw, ImVec2(places.namesLeft, top), ImVec2(places.tracesLeft, bottom),
              ImGui::GetColorU32(ImGuiCol_WindowBg));
  pixels.fill(draw, ImVec2(places.tracesLeft, top), ImVec2(places.tracesRight, bottom), frame_.colors.background);
  if (lane.key.kind == wv::LaneKind::Channel) {
    pixels.fill(draw, ImVec2(places.tracesLeft, top), ImVec2(places.tracesRight, bottom),
                color32(wv::laneBackgroundFor(frame_.colorOf(lane.source), frame_.dark)));
    headers.drawDraggedChannel(lane.source, top);
    signals.drawDragged(lane.source, top, bottom, axis);
  } else {
    decoders.draw(wv::PlacedLane{lane, wv::LanePlacement::Scroll, top, lanes_.top, lanes_.bottom},
                  LaneLook::Dragged);
  }
  addEdgeCentredOutline(draw, ImVec2(places.namesLeft, top), ImVec2(places.tracesRight, bottom), frame_.colors.accent,
                        0.0f, edge * 1.5f);
}

void GuiApp::LaneDragging::drawInsertionLine(double insertionY) const {
  const float thickness = (std::max)(2.0f, std::round(2.0f * frame_.scale));
  const float y = std::clamp(lanes_.top + static_cast<float>(insertionY), lanes_.top + thickness * 0.5f,
                             lanes_.bottom - thickness * 0.5f);
  ImGui::GetWindowDrawList()->AddLine(pixelCentre(frame_.places.namesLeft, y), pixelCentre(frame_.places.tracesRight, y),
                                      frame_.colors.accent, thickness);
}

void GuiApp::LaneDragging::scrollAtEdge() const {
  if (!frame_.lanes.scroll()) return;
  const double step = wv::autoScrollDelta(pointerY_, frame_.lanes.regions, static_cast<double>(frame_.sizes.channelLane),
                                          static_cast<double>(std::round(frame_.sizes.em * 0.5f)));
  if (step != 0.0) {
    ImGui::SetScrollY(static_cast<float>(
      std::clamp(static_cast<double>(lanes_.scroll) + step, 0.0, frame_.lanes.regions.maxScroll)));
  }
}

}
