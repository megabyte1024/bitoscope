/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <color_choice.h>
#include <cursors.h>
#include <decoder_chain_config.h>
#include <decoder_lane_model.h>
#include <flag.h>
#include <lane_display.h>
#include <lane_layout.h>
#include <lane_regions.h>
#include <lanes_on_screen.h>
#include <marker_list.h>
#include <popup.h>
#include <time_ruler.h>
#include <viewport.h>
#include <waveform_source.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "gui_app.h"
#include "session_waveform.h"
#include "waveform_renderer.h"
#include "waveform_shapes.h"

namespace bitoscope::gui {

inline constexpr float kGrabWidth = 5.0f;
inline constexpr float kNameDividerWidth = 6.0f;

struct LaneSizes {
  float em = 0.0f;
  float ruler = 0.0f;
  float channelLane = 0.0f;
  float decoderRow = 0.0f;
  float lanePad = 0.0f;
  waveform_view::WaveBand wave;
  float header = 0.0f;
  float headerRowGap = 0.0f;
  float icon = 0.0f;
  std::uint32_t iconPixels = 1;
  ImVec2 iconPadding;
  float iconGap = 0.0f;
  float dimensionLabel = 0.0f;
  float dimensionRowGap = 0.0f;
  float bracketStep = 0.0f;
};

LaneSizes laneSizes(float em);

std::uint64_t viewTotalOf(const gui_waveform_frame::WaveformSourceChain& sources, std::uint64_t total);

struct WaveformColors {
  ImU32 text = 0;
  ImU32 muted = 0;
  ImU32 accent = 0;
  ImU32 selection = 0;
  ImU32 background = 0;
  ImU32 grid = 0;
};

struct WaveformPlaces {
  float gutterLeft = 0.0f;
  float namesLeft = 0.0f;
  float namesWidth = 0.0f;
  float namesWidest = 0.0f;
  float tracesLeft = 0.0f;
  float tracesRight = 0.0f;
  float tracesWidth = 0.0f;
  std::uint32_t columnCount = 0;
  float rulerTop = 0.0f;
  float rulerBottom = 0.0f;
  float flagTop = 0.0f;
  float flagBottom = 0.0f;
  float lanesWidth = 0.0f;
  float lanesHeight = 0.0f;
  ImRect scrollBar;
};

struct ArrangedLanes {
  waveform_view::LaneDisplay all;
  waveform_view::LaneDisplay withoutDragged;
  waveform_view::LaneRegions3 regions;
  bool dragging = false;

  bool scroll() const { return regions.maxScroll > 0.0; }
};

enum class LaneLook { InPlace, Dragged };

struct LanesOnScreen {
  float top = 0.0f;
  float bottom = 0.0f;
  float scroll = 0.0f;
  std::vector<waveform_view::PlacedLane> shown;
  std::vector<waveform_view::PlacedLane> placed;
};

class TimeAxis {
 public:
  TimeAxis(const waveform_view::Viewport& view, const WaveformPlaces& places, float framebufferScale);

  const waveform_view::Viewport& columns() const { return columns_; }
  float x(std::uint64_t sample) const;
  float xOfColumn(double column) const;

 private:
  waveform_view::Viewport columns_;
  float left_;
  float framebufferScale_;
};

struct ShownTime {
  TimeAxis axis;
  std::vector<waveform_view::RulerTick> ticks;

  void drawGrid(ImDrawList* draw, ImU32 color, float top, float bottom) const;
};

struct WidthLabel {
  std::string text;
  waveform_view::FlagRect rect;
};

struct RulerPointer {
  bool hovered = false;
  bool active = false;
  std::optional<waveform_view::MarkerId> flag;
};

struct TracesPointer {
  bool hovered = false;
  bool active = false;
  bool resting = false;
  double x = 0.0;
};

struct GuiApp::WaveformFrame {
  WaveformFrame(GuiApp& app, gui_session::SessionId sessionId, SessionUi& ui, float namesWanted, float tracesLeast);

  std::uint32_t deviceOf(std::uint32_t lane) const;
  const waveform_view::ColorChoice& colorOf(std::uint32_t lane) const;
  waveform_view::Viewport& view() const { return *waveform.viewport; }
  TimeAxis axis() const { return {view(), places, pixels.framebufferScale()}; }
  std::optional<WidthLabel> widthLabel(const waveform_view::CursorPair& pair, const TimeAxis& axis) const;
  float grabWidth() const { return kGrabWidth * scale; }
  float selectionLineWidth() const { return 2.0f * scale; }

  GuiApp& app;
  const gui_session::SessionId sessionId;
  const gui_popup::Owner popupOwner;
  SessionUi& ui;
  SessionWaveform& waveform;
  WaveformRenderer* const renderer;

  const waveform_view::WaveformSource& source;
  const std::uint64_t total;
  const bool live;
  const bool idle;
  const bool trimmable;
  const std::uint64_t viewTotal;
  const waveform_view::CursorPair cursorsAtStart;
  const bool cursorsGrabbable;

  const float scale;
  const bool dark;
  const PixelGrid pixels;
  const LaneSizes sizes;
  const WaveformColors colors;

  std::vector<gui_decode::DecoderReads> decoderReads;
  std::vector<std::optional<std::size_t>> bracketSlots;
  std::vector<gui_decode::DecoderLaneModel> decoderLanes;
  WaveformPlaces places;
  ArrangedLanes lanes;

 private:
  void modelDecoders(std::span<const std::uint32_t> channelsShown);
  void placeNames(float namesWanted, float tracesLeast);
  void arrangeLanes(std::span<const std::uint32_t> channelsShown);
  void placeTraces();
};

}
