/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_drawing.h"

#include <channel_colors.h>
#include <decoder_labels.h>
#include <decoder_settings.h>
#include <find_lanes.h>
#include <frame_probe.h>
#include <interaction.h>
#include <live_view.h>
#include <numbers_as_text.h>
#include <strip_cut.h>
#include <time_ruler.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "decoder_lanes.h"
#include "lane_dragging.h"
#include "signal_lanes.h"
#include "tr.h"
#include "waveform_overlays.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gd = gui_decode;

namespace {

constexpr float kRulerLabelSpacing = 90.0f;
constexpr int kMinorTicks = 5;

ImS64 scrollBarInput(const ImRect& bar, ImGuiID id, const wv::ScrollRange& range) {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  ImDrawList scratch(ImGui::GetDrawListSharedData());
  scratch._ResetForNewFrame();
  ImDrawList* real = window->DrawList;
  window->DrawList = &scratch;
  ImS64 position = range.position;
  ImGui::ScrollbarEx(bar, id, ImGuiAxis_X, &position, range.visible, range.contents, ImDrawFlags_RoundAll);
  window->DrawList = real;
  return position;
}

void drawScrollBar(const ImRect& bar, ImGuiID id, const wv::ScrollRange& range) {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  const ImGuiStyle& style = ImGui::GetStyle();
  if (bar.GetWidth() <= 0.0f || bar.GetHeight() <= 0.0f) return;
  ImRect inner = bar;
  inner.Expand(-std::trunc((std::min)(style.ScrollbarPadding, (std::min)(bar.GetWidth(), bar.GetHeight()) * 0.5f)));
  const float length = inner.GetWidth();
  if (length < 1.0f) return;
  const ImS64 whole =
    (std::max)((std::max)(static_cast<ImS64>(range.contents), static_cast<ImS64>(range.visible)), ImS64{1});
  const float grabMin = (std::min)(inner.GetWidth(), style.GrabMinSize);
  const float grabPixels = static_cast<float>(static_cast<int>(
    (std::clamp)(length * (static_cast<float>(range.visible) / static_cast<float>(whole)), grabMin, length)));
  const ImS64 scrollMax =
    (std::max)(ImS64{1}, static_cast<ImS64>(range.contents - range.visible));
  const float ratio = ImSaturate(static_cast<float>(range.position) / static_cast<float>(scrollMax));
  const float grabNorm = ratio * (length - grabPixels) / length;
  const bool held = ImGui::GetActiveID() == id;
  const bool hovered = ImGui::GetHoveredID() == id;
  window->DrawList->AddRectFilled(bar.Min, bar.Max, ImGui::GetColorU32(ImGuiCol_ScrollbarBg), window->WindowRounding,
                                  ImDrawFlags_RoundAll);
  const float grabLeft = ImLerp(inner.Min.x, inner.Max.x, grabNorm);
  window->DrawList->AddRectFilled(
    ImVec2(grabLeft, inner.Min.y), ImVec2(grabLeft + grabPixels, inner.Max.y),
    ImGui::GetColorU32(held ? ImGuiCol_ScrollbarGrabActive : hovered ? ImGuiCol_ScrollbarGrabHovered
                                                                      : ImGuiCol_ScrollbarGrab),
    style.ScrollbarRounding);
}

}

GuiApp::WaveformDrawing::WaveformDrawing(const WaveformFrame& frame)
    : frame_(frame), waveform_(frame.waveform), input_(frame) {}

void GuiApp::WaveformDrawing::draw() {
  const WaveformPlaces& places = frame_.places;
  const std::optional<gd::FindMatch> reveal = placeView();
  const ImGuiID scrollBarId = ImGui::GetID("hscroll");
  const wv::ScrollRange range = wv::scrollRangeFor(frame_.view(), frame_.viewTotal);
  if (const ImS64 dragged = scrollBarInput(places.scrollBar, scrollBarId, range); dragged != range.position) {
    wv::scrollTo(frame_.view(), dragged, frame_.viewTotal);
  }
  const RulerPointer ruler = input_.takeRuler();

  ShownTime time{frame_.axis(), {}};
  ImGui::SetCursorScreenPos(ImVec2(places.namesLeft, places.rulerBottom));
  const ImGuiWindowFlags lanesFlags =
    ImGuiWindowFlags_NoScrollWithMouse |
    (frame_.lanes.scroll() ? ImGuiWindowFlags_AlwaysVerticalScrollbar : ImGuiWindowFlags_NoScrollbar);
  if (ImGui::BeginChild("lanes", ImVec2(places.lanesWidth, places.lanesHeight), ImGuiChildFlags_None, lanesFlags)) {
    time = drawLanes(reveal, ruler);
  }
  ImGui::EndChild();

  BITOSCOPE_DRAW_PART(rulerPart, frame_.app.frameProbe_, DotsOverlays);
  frame_.app.drawFindBox(waveform_, places.tracesRight, places.rulerBottom, frame_.dark);
  drawRuler(time, ruler);
  drawScrollBar(places.scrollBar, scrollBarId, wv::scrollRangeFor(frame_.view(), frame_.viewTotal));
  input_.takeMarkerKeys();
}

std::optional<gd::FindMatch> GuiApp::WaveformDrawing::placeView() const {
  const auto width = static_cast<std::uint32_t>(frame_.places.tracesWidth);
  const std::uint64_t requested = waveform_.sources.requestedSamples();
  if (!waveform_.viewport) {
    waveform_.viewport.emplace(frame_.source.sampleRateMilliHz(), width);
  }
  wv::Viewport& view = frame_.view();
  view.setWidthPixels(width);
  view.setTimeOriginSample(static_cast<std::int64_t>(waveform_.sources.timeZero()));
  if (!waveform_.fitted) {
    bool carried = false;
    if (frame_.idle) {
      wv::fitIdleView(view, requested);
    } else {
      carried = wv::viewForCapture(view, waveform_.carriedView, requested, frame_.viewTotal);
    }
    waveform_.liveEdge.placed(view, carried, frame_.total);
    waveform_.fittedRequestedSamples = requested;
    waveform_.fitted = true;
  } else {
    view.clampToLimits(frame_.viewTotal);
    if (frame_.live) {
      waveform_.liveEdge.follow(view, frame_.total);
    }
  }
  const auto firstShown = static_cast<std::uint64_t>((std::max)(0.0, std::floor(view.firstVisibleSample())));
  const std::optional<gd::FindMatch> reveal =
    frame_.app.updateFind(frame_.ui, frame_.lanes.all, frame_.decoderLanes, firstShown);
  if (reveal) {
    wv::panToShow(view, reveal->begin, reveal->end, frame_.viewTotal);
  }
  if (const std::optional<std::uint64_t> match = std::exchange(waveform_.matchReveal, std::nullopt)) {
    wv::panToShow(view, *match, *match + 1, frame_.viewTotal);
  }
  return reveal;
}

ShownTime GuiApp::WaveformDrawing::drawLanes(const std::optional<gd::FindMatch>& reveal, const RulerPointer& ruler) {
  const LanesOnScreen lanes = placeLanes(reveal);
  drawBackgrounds(lanes);

  LaneHeaders headers(frame_, lanes);
  {
    BITOSCOPE_DRAW_PART(headersPart, frame_.app.frameProbe_, Headers);
    headers.drawChannels();
    headers.takeDecoderClicks();
  }
  input_.takeNameDivider(lanes, headers);
  const TracesPointer pointer = input_.takeTraces(ruler, lanes);

  ShownTime time{frame_.axis(), wv::buildTimeRuler(frame_.view(), kRulerLabelSpacing * frame_.scale, kMinorTicks,
                                                   [](const std::string& label) {
                                                     return static_cast<double>(ImGui::CalcTextSize(label.c_str()).x);
                                                   })};
  DecoderLanes decoders(frame_, time, pointer, headers);
  for (const wv::PlacedLane& lane : lanes.shown) {
    if (lane.lane.key.kind == wv::LaneKind::Decoder) {
      decoders.draw(lane, LaneLook::InPlace);
    }
  }
  input_.openSignalMenu(lanes, pointer, decoders.rowMenuOpened());
  endNameEdit(headers);

  const SignalLanes signals(frame_);
  {
    BITOSCOPE_DRAW_PART(columnsPart, frame_.app.frameProbe_, Columns);
    signals.updateColumns(lanes, time.axis);
  }
  {
    BITOSCOPE_DRAW_PART(uploadPart, frame_.app.frameProbe_, Upload);
    signals.uploadColumns(lanes);
  }

  BITOSCOPE_DRAW_PART(overlaysPart, frame_.app.frameProbe_, DotsOverlays);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(frame_.places.tracesLeft, lanes.top), ImVec2(frame_.places.tracesRight, lanes.bottom), true);
  drawGridBetweenDecoders(lanes, time);
  signals.draw(lanes, time.axis);
  const WaveformOverlays overlays(frame_, lanes, time.axis);
  overlays.drawCursors();
  overlays.drawMarkers();
  overlays.drawCurrentMatch();
  overlays.drawPointerLine(pointer);
  overlays.drawTrim();
  overlays.drawPulse(pointer);
  draw->PopClipRect();
  drawStackRules(lanes);

  LaneDragging dragging(frame_, lanes);
  dragging.drawBrackets();
  dragging.dragOrDrop(headers, decoders, signals, time.axis);
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    waveform_.laneDrag.candidate.reset();
  }
  commitDecoderNameNowThatLanesAreDrawn(headers.typedDecoderName());
  input_.openLaneMenu(lanes, headers);
  return time;
}

LanesOnScreen GuiApp::WaveformDrawing::placeLanes(const std::optional<gd::FindMatch>& reveal) const {
  const wv::LaneRegions3& regions = frame_.lanes.regions;
  const float contentHeightOfThisFrame = static_cast<float>(regions.contentHeight);
  LanesOnScreen lanes;
  lanes.top = ImGui::GetWindowPos().y;
  lanes.bottom = lanes.top + frame_.places.lanesHeight;
  lanes.scroll = static_cast<float>(
    wv::laneScrollInRange(ImGui::GetScrollY(), contentHeightOfThisFrame, frame_.places.lanesHeight));
  if (reveal && reveal->decoder < frame_.decoderLanes.size()) {
    const double rowHeight = frame_.sizes.decoderRow;
    const std::optional<std::size_t> slot = gd::shownRowSlot(frame_.decoderLanes[reveal->decoder].rows, reveal->row);
    if (const auto rowTop = gd::findRowScrollTop(frame_.lanes.withoutDragged, reveal->decoder, slot, rowHeight)) {
      lanes.scroll = static_cast<float>(std::clamp(
        wv::scrollToShowRow(lanes.scroll, regions.scrollHeight, *rowTop, rowHeight), 0.0, regions.maxScroll));
    }
  }
  if (lanes.scroll != ImGui::GetScrollY()) {
    waveform_.laneGlide.stop();
    ImGui::SetScrollY(lanes.scroll);
  }
  ImGui::SetCursorPos(ImVec2(0, 0));
  ImGui::Dummy(ImVec2(1.0f, contentHeightOfThisFrame));
  wv::PlacedLanes placed = wv::placeLanes(frame_.lanes.withoutDragged, regions, lanes.top, lanes.scroll);
  lanes.shown = std::move(placed.onScreen);
  lanes.placed = std::move(placed.placed);
  return lanes;
}

void GuiApp::WaveformDrawing::drawBackgrounds(const LanesOnScreen& lanes) const {
  const WaveformPlaces& places = frame_.places;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  frame_.pixels.fill(draw, ImVec2(places.tracesLeft, lanes.top), ImVec2(places.tracesRight, lanes.bottom),
                     frame_.colors.background);
  for (const wv::PlacedLane& lane : lanes.shown) {
    if (lane.lane.key.kind == wv::LaneKind::Channel) {
      frame_.pixels.fill(draw, ImVec2(places.tracesLeft, lane.visibleTop()),
                         ImVec2(places.tracesRight, lane.visibleBottom()),
                         color32(wv::laneBackgroundFor(frame_.colorOf(lane.lane.source), frame_.dark)));
    }
  }
}

void GuiApp::WaveformDrawing::drawGridBetweenDecoders(const LanesOnScreen& lanes, const ShownTime& time) const {
  std::vector<wv::YInterval> decoders;
  for (const wv::PlacedLane& lane : lanes.shown) {
    if (lane.lane.key.kind == wv::LaneKind::Decoder) {
      decoders.push_back({static_cast<double>(lane.visibleTop()), static_cast<double>(lane.visibleBottom())});
    }
  }
  for (const wv::YInterval& piece : wv::cutStrips({lanes.top + 0.5, lanes.bottom + 0.5}, decoders)) {
    time.drawGrid(ImGui::GetWindowDrawList(), frame_.colors.grid, static_cast<float>(piece.top),
                  static_cast<float>(piece.bottom));
  }
}

void GuiApp::WaveformDrawing::drawStackRules(const LanesOnScreen& lanes) const {
  const wv::LaneRegions3& regions = frame_.lanes.regions;
  const auto rule = [&](double at) {
    const float y = lanes.top + static_cast<float>(at);
    ImGui::GetWindowDrawList()->AddLine(pixelCentre(frame_.places.namesLeft, y),
                                        pixelCentre(frame_.places.tracesRight, y), withAlpha(frame_.colors.muted, 0.5f),
                                        1.0f);
  };
  if (regions.topHeight > 0.0) {
    rule(regions.topTop + regions.topHeight);
  }
  if (regions.bottomHeight > 0.0) {
    rule(regions.bottomTop);
  }
}

void GuiApp::WaveformDrawing::endNameEdit(const LaneHeaders& headers) const {
  if (waveform_.nameEdit.lane && !headers.nameFieldDrawn()) {
    waveform_.nameEdit = {};
  }
  if (waveform_.decoderNameRefusal && ImGui::GetFrameCount() > waveform_.decoderNameRefusal->frame &&
      (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
    waveform_.decoderNameRefusal.reset();
  }
}

void GuiApp::WaveformDrawing::commitDecoderNameNowThatLanesAreDrawn(const std::optional<TypedDecoderName>& typed) const {
  GuiApp& app = frame_.app;
  std::vector<gd::DecoderConfig>& decoders = frame_.ui.decoders;
  if (!typed || typed->decoder >= decoders.size()) return;
  const std::string oldId = decoders[typed->decoder].id();
  const auto committed = gd::commitDecoderName(decoders, typed->decoder, typed->text, app.decoderRegistry());
  if (!committed) {
    waveform_.decoderNameRefusal =
      SessionWaveform::DecoderNameRefusal{oldId, committed.error(), ImGui::GetFrameCount()};
    app.logger_.logf(log::LogLevel::warning, "decode", "decoder '{}' not renamed: {}",
                     gd::displayInstanceName(decoders[typed->decoder], app.decoderRegistry()), committed.error());
  } else if (*committed) {
    DecoderSettingsChange change;
    change.setup = true;
    app.applyDecoderSettingsChange(frame_.sessionId, frame_.ui, change);
  }
}

void GuiApp::WaveformDrawing::drawRuler(const ShownTime& time, const RulerPointer& pointer) const {
  const WaveformPlaces& places = frame_.places;
  const float height = frame_.sizes.ruler;
  const ImVec2 min(places.tracesLeft, places.rulerTop);
  const ImVec2 max(places.tracesRight, places.rulerBottom);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  frame_.pixels.fill(draw, ImVec2(places.gutterLeft, places.rulerTop), max, ImGui::GetColorU32(ImGuiCol_MenuBarBg));
  draw->PushClipRect(min, max, true);
  for (const wv::RulerTick& tick : time.ticks) {
    const float x = time.axis.x(static_cast<std::uint64_t>(tick.sample));
    const float length = height * (tick.major ? 0.4f : 0.2f);
    draw->AddLine(ImVec2(x, max.y - length + 0.5f), ImVec2(x, max.y + 0.5f),
                  tick.major ? frame_.colors.text : frame_.colors.muted);
    if (tick.major && !tick.label.empty()) {
      const ImVec2 size = ImGui::CalcTextSize(tick.label.c_str());
      const float textX = places.tracesLeft + static_cast<float>(tick.labelPixelX);
      draw->AddText(ImVec2(textX, places.rulerTop + (height * 0.6f - size.y) * 0.5f), frame_.colors.text,
                    tick.label.c_str());
    }
  }
  drawRulerFlags(time.axis, pointer);
  draw->PopClipRect();
  drawSampleRate();
}

void GuiApp::WaveformDrawing::drawRulerFlags(const TimeAxis& axis, const RulerPointer& pointer) const {
  const WaveformPlaces& places = frame_.places;
  const float em = frame_.sizes.em;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (waveform_.showCursors && waveform_.cursors) {
    drawFlag(draw, axis.x(waveform_.cursors->first()), places.flagTop, frame_.colors.accent, std::string(), em);
    drawFlag(draw, axis.x(waveform_.cursors->second()), places.flagTop, frame_.colors.accent, std::string(), em);
  }
  if (!waveform_.markers.empty()) {
    const ImU32 color = color32(wv::markerColor(frame_.dark));
    const std::vector<wv::Marker>& markers = waveform_.markers.markers();
    const std::vector<std::string> labels = wv::markerLabels(waveform_.markers, waveform_.selectedMarker, pointer.flag,
                                                             frame_.source.sampleRateMilliHz());
    for (std::size_t i = 0; i < markers.size(); ++i) {
      const float x = axis.x(markers[i].sample);
      if (x < places.tracesLeft - 1.0f || x > places.tracesRight + 1.0f) {
        continue;
      }
      drawFlag(draw, x, places.flagTop, color, labels[i], em);
      if (waveform_.selectedMarker == markers[i].id) {
        const ImRect flag = markerFlagRect(x, places.flagTop, labels[i], em);
        draw->AddRect(flag.Min, flag.Max, frame_.colors.selection, em * 0.15f, frame_.selectionLineWidth(),
                      ImDrawFlags_StrokeOutside);
      }
    }
  }
  frame_.app.drawMatchTicks(draw, frame_.ui, {places.tracesLeft, places.tracesWidth, places.rulerBottom,
                                              frame_.sizes.ruler, frame_.pixels.lineWidth()});
  if (const auto match = currentMatchFlag(frame_.ui)) {
    const float x = axis.x(match->first);
    if (x >= places.tracesLeft && x <= places.tracesRight) {
      drawFlag(draw, x, places.flagTop, ImGui::GetColorU32(triggerPointColor(frame_.dark)), match->second, em);
    }
  }
}

void GuiApp::WaveformDrawing::drawSampleRate() const {
  const WaveformPlaces& places = frame_.places;
  const std::string rate = display_text::formatFrequency(frame_.source.sampleRateMilliHz());
  ImGui::GetWindowDrawList()->AddText(ImVec2(places.namesLeft + ImGui::GetStyle().ItemSpacing.x,
                                             places.rulerTop + (frame_.sizes.ruler - frame_.sizes.em) * 0.5f),
                                      frame_.colors.muted, rate.c_str());
  if (ImGui::IsMouseHoveringRect(ImVec2(places.namesLeft, places.rulerTop),
                                 ImVec2(places.tracesLeft, places.rulerBottom)) &&
      ImGui::IsWindowHovered()) {
    ImGui::SetTooltip("%s", trf("{} at {}, {} channels",
                                trfn("{} sample", "{} samples", frame_.total,
                                     display_text::withThousands(frame_.total)),
                                rate, frame_.source.channelCount())
                              .c_str());
  }
}

}
