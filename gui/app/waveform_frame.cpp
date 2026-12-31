/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_frame.h"

#include <bracket.h>
#include <channel_selection.h>
#include <decoder_labels.h>
#include <dimension_layout.h>
#include <lane_name_fit.h>
#include <live_view.h>
#include <numbers_as_text.h>
#include <waveform_pixel.h>

#include <algorithm>
#include <cmath>
#include <format>

#include "measured_text.h"
#include "platform_services.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gd = gui_decode;

namespace {

using Shows = gui_waveform_frame::WaveformSourceChain::Shows;

constexpr float kRulerEm = 1.9f;
constexpr float kLaneEm = 2.2f;
constexpr float kLanePadEm = 0.3f;
constexpr float kDecoderLaneEm = 1.8f;
constexpr float kBandTop = 0.2f;
constexpr float kBandBottom = 0.75f;
constexpr float kTriggerIconEm = 0.78f;
constexpr float kTriggerFramePadXEm = 0.14f;
constexpr float kTriggerFramePadYEm = 0.10f;
constexpr float kTriggerGapEm = 0.14f;
constexpr float kHeaderRowGapEm = 0.2f;
constexpr float kDimensionRowGapEm = 0.3f;
constexpr float kBracketSlotEm = 0.8f;

float framebufferScaleNow() {
  const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
  return scale > 0.0f ? scale : 1.0f;
}

WaveformColors waveformColors(bool dark) {
  WaveformColors colors;
  colors.text = ImGui::GetColorU32(ImGuiCol_Text);
  colors.muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
  colors.accent = ImGui::GetColorU32(ImGuiCol_SliderGrab);
  colors.selection = ImGui::GetColorU32(ImGuiCol_Header);
  colors.background = color32(wv::traceBackground(dark));
  colors.grid = withAlpha(colors.muted, dark ? 0.18f : 0.22f);
  return colors;
}

}

std::uint64_t viewTotalOf(const gui_waveform_frame::WaveformSourceChain& sources, std::uint64_t total) {
  switch (sources.shows()) {
  case Shows::Live:
    return wv::liveViewTotal(total, sources.requestedSamples());
  case Shows::Nothing:
    return wv::idleViewTotal(sources.requestedSamples());
  default:
    return total;
  }
}

LaneSizes laneSizes(float em) {
  LaneSizes sizes;
  sizes.em = em;
  sizes.ruler = std::round(em * kRulerEm);
  sizes.decoderRow = std::round(em * kDecoderLaneEm);
  sizes.lanePad = std::round(em * kLanePadEm);
  sizes.icon = std::round(em * kTriggerIconEm);
  sizes.iconPixels = static_cast<std::uint32_t>((std::max)(1.0f, sizes.icon));
  sizes.iconPadding = ImVec2(std::round(em * kTriggerFramePadXEm), std::round(em * kTriggerFramePadYEm));
  sizes.iconGap = std::round(em * kTriggerGapEm);
  sizes.headerRowGap = std::round(em * kHeaderRowGapEm);
  sizes.header = em + sizes.headerRowGap + (sizes.icon + sizes.iconPadding.y * 2.0f);
  sizes.dimensionLabel = dimensionLabelFrameHeight(em);
  sizes.dimensionRowGap = std::round(em * kDimensionRowGapEm);
  sizes.bracketStep = std::round(em * kBracketSlotEm);

  const float basePitch = std::round(em * kLaneEm);
  const float waveHeight = basePitch * (kBandBottom - kBandTop);
  const float dimensionsPitch =
    static_cast<float>(wv::dimensionRowsPitch(waveHeight, sizes.dimensionLabel, sizes.dimensionRowGap));
  sizes.channelLane = wv::lanePitch(wv::lanePitch(basePitch, sizes.header), dimensionsPitch);
  sizes.wave = wv::waveBand(sizes.channelLane, waveHeight);
  return sizes;
}

TimeAxis::TimeAxis(const wv::Viewport& view, const WaveformPlaces& places, float framebufferScale)
    : columns_(view.resampled(places.columnCount)), left_(places.tracesLeft), framebufferScale_(framebufferScale) {}

float TimeAxis::x(std::uint64_t sample) const {
  return xOfColumn(columns_.samplePixelX(static_cast<std::int64_t>(sample)));
}

float TimeAxis::xOfColumn(double column) const {
  return static_cast<float>(wv::overlayColumnX(left_, framebufferScale_, column));
}

void ShownTime::drawGrid(ImDrawList* draw, ImU32 color, float top, float bottom) const {
  for (const wv::RulerTick& tick : ticks) {
    if (tick.major) {
      verticalLine(draw, axis.x(static_cast<std::uint64_t>(tick.sample)), top, bottom, color, 1.0f);
    }
  }
}

GuiApp::WaveformFrame::WaveformFrame(GuiApp& owner, gui_session::SessionId id, SessionUi& session, float namesWanted,
                                     float tracesLeast)
    : app(owner),
      sessionId(id),
      popupOwner{id},
      ui(session),
      waveform(*session.waveform),
      renderer(owner.platform_.waveformRenderer()),
      source(*waveform.sources.source()),
      total(source.sampleCount()),
      live(waveform.sources.shows() == Shows::Live),
      idle(waveform.sources.shows() == Shows::Nothing),
      trimmable(waveform.sources.shows() == Shows::Kept),
      viewTotal(viewTotalOf(waveform.sources, total)),
      cursorsAtStart(waveform.cursors.value_or(wv::CursorPair(0, 0))),
      cursorsGrabbable(waveform.showCursors && waveform.cursors.has_value()),
      scale(owner.look_.scale()),
      dark(owner.look_.dark()),
      pixels(scale, framebufferScaleNow()),
      sizes(laneSizes(ImGui::GetFontSize())),
      colors(waveformColors(dark)) {
  const std::vector<std::uint32_t> channelsShown =
    ui.settings ? wv::visibleLanes(waveform.sources.laneDevice(), ui.settings->channels)
                : wv::shownLanes(waveform.sources.laneDevice().size(), ui.fileLanesShown);
  modelDecoders(channelsShown);
  placeNames(namesWanted, tracesLeast);
  arrangeLanes(channelsShown);
  placeTraces();
}

std::uint32_t GuiApp::WaveformFrame::deviceOf(std::uint32_t lane) const {
  const std::vector<std::uint32_t>& devices = waveform.sources.laneDevice();
  return lane < devices.size() ? devices[lane] : lane;
}

const wv::ColorChoice& GuiApp::WaveformFrame::colorOf(std::uint32_t lane) const {
  static const wv::ColorChoice kFallback = wv::ColorChoice::palette(0);
  const std::uint32_t device = deviceOf(lane);
  return device < ui.channelColors.size() ? ui.channelColors[device] : kFallback;
}

std::optional<WidthLabel> GuiApp::WaveformFrame::widthLabel(const wv::CursorPair& pair, const TimeAxis& axis) const {
  if (!waveform.showCursors) return std::nullopt;
  const std::string time = measured_text::formatTimePs(pair.deltaTimePicoseconds(source.sampleRateMilliHz()));
  const auto frequency = pair.deltaFrequencyMilliHz(source.sampleRateMilliHz());
  WidthLabel label;
  label.text = frequency ? std::format("{} | {}", time, measured_text::formatFrequencyRounded(*frequency, 2)) : time;
  const ImVec2 size = ImGui::CalcTextSize(label.text.c_str());
  const double midpointX = (axis.x(pair.first()) + axis.x(pair.second())) * 0.5;
  label.rect = wv::widthLabelRect(midpointX, static_cast<double>(places.tracesLeft),
                                  static_cast<double>(places.tracesRight), static_cast<double>(places.rulerTop),
                                  static_cast<double>(sizes.ruler), size.x, size.y, sizes.em);
  return label;
}

void GuiApp::WaveformFrame::modelDecoders(std::span<const std::uint32_t> channelsShown) {
  const std::vector<std::uint32_t>& devices = waveform.sources.laneDevice();
  const std::size_t count = ui.decoders.size();
  std::vector<bool> hasBracket(count, false);
  for (std::size_t d = 0; d < count; ++d) {
    decoderReads.push_back(gd::decoderReads(ui.decoders, d));
    const bool readsShownChannel = std::ranges::any_of(decoderReads[d].channels, [&](std::uint32_t device) {
      return std::ranges::any_of(channelsShown, [&](std::uint32_t lane) {
        return lane < devices.size() && devices[lane] == device;
      });
    });
    hasBracket[d] = readsShownChannel || !decoderReads[d].decoders.empty();
  }
  bracketSlots = wv::bracketSlots(hasBracket);

  ui.laneLabels.refresh(ui.decoders, app.decoderRegistry());
  decoderLanes.reserve(count);
  for (std::size_t d = 0; d < count; ++d) {
    gd::DecoderLaneModelInput input;
    input.store = &ui.lanes.annotations;
    input.index = d;
    input.labels = &ui.laneLabels.at(d);
    input.capture = ui.laneView ? &*ui.laneView : nullptr;
    input.showDerived = app.prefs_.showBits;
    input.rowPitch = sizes.decoderRow;
    decoderLanes.push_back(gd::decoderLaneModel(input));
  }
}

void GuiApp::WaveformFrame::placeNames(float namesWanted, float tracesLeast) {
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const ImVec2 room = ImGui::GetContentRegionAvail();
  const auto brackets = std::ranges::count_if(bracketSlots, [](const auto& slot) { return slot.has_value(); });
  const float gutter =
    static_cast<float>(wv::bracketGutterWidth(static_cast<std::size_t>(brackets), sizes.bracketStep));
  wv::LaneNameFitInput fit;
  fit.available = room.x;
  fit.gutter = gutter;
  fit.wanted = namesWanted;
  fit.laneMinimum = gui_prefs::laneNameWidthPixels(gui_prefs::kLaneNameWidthMinCentiEm, sizes.em, 0.0f);
  fit.tracesMinimum = tracesLeast;
  const wv::LaneNameFit names = wv::fitLaneNameWidth(fit);

  places.namesLeft = start.x + gutter;
  places.gutterLeft = places.namesLeft - gutter;
  places.namesWidth = std::floor(static_cast<float>(names.laneNameWidth));
  places.namesWidest = static_cast<float>(names.widest);
  places.tracesLeft = places.namesLeft + places.namesWidth;
  places.rulerTop = start.y;
  places.rulerBottom = places.rulerTop + sizes.ruler;
  places.flagTop = places.rulerTop + selectionLineWidth();
  places.flagBottom = cursorFlagRect(0.0f, places.flagTop, sizes.em).Max.y;
  places.lanesWidth = room.x - gutter;
  places.lanesHeight = (std::max)(sizes.channelLane, room.y - sizes.ruler - ImGui::GetStyle().ScrollbarSize);
}

void GuiApp::WaveformFrame::arrangeLanes(std::span<const std::uint32_t> channelsShown) {
  ui.laneOrder.sync(waveform.sources.laneDevice(), ui.decoders.size());
  std::vector<double> decoderHeights;
  for (const gd::DecoderLaneModel& lane : decoderLanes) decoderHeights.push_back(lane.height);
  lanes.dragging = waveform.laneDrag.dragged.has_value();
  lanes.all = wv::laneDisplay(ui.laneOrder, waveform.sources.laneDevice(), channelsShown, decoderHeights,
                              sizes.channelLane, sizes.lanePad);
  lanes.withoutDragged = lanes.dragging ? wv::withoutLane(lanes.all, *waveform.laneDrag.dragged) : lanes.all;
  lanes.regions = wv::laneRegions3(places.lanesHeight, lanes.withoutDragged.scrollContentHeight,
                                   lanes.withoutDragged.topHeight, lanes.withoutDragged.bottomHeight,
                                   sizes.channelLane, lanes.dragging, sizes.decoderRow);
}

void GuiApp::WaveformFrame::placeTraces() {
  const float scrollBar = ImGui::GetStyle().ScrollbarSize;
  places.tracesWidth =
    std::floor((std::max)(1.0f, places.lanesWidth - places.namesWidth - (lanes.scroll() ? scrollBar : 0.0f)));
  places.tracesRight = places.tracesLeft + places.tracesWidth;
  const float framebufferScale = pixels.framebufferScale();
  places.columnCount =
    framebufferScale == 1.0f
      ? static_cast<std::uint32_t>(places.tracesWidth)
      : (std::max)(1u, static_cast<std::uint32_t>(std::lround(places.tracesWidth * framebufferScale)));
  const float lanesBottom = places.rulerBottom + places.lanesHeight;
  places.scrollBar = ImRect(ImVec2(places.tracesLeft, lanesBottom), ImVec2(places.tracesRight, lanesBottom + scrollBar));
}

}
