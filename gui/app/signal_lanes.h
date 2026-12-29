/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <lane_order.h>
#include <lanes_on_screen.h>
#include <signal_style.h>

#include <array>
#include <cstdint>
#include <span>

#include "waveform_frame.h"
#include "waveform_renderer.h"

namespace bitoscope::gui {

inline constexpr std::array<waveform_view::LanePlacement, 3> kPlacements{
  waveform_view::LanePlacement::Top, waveform_view::LanePlacement::Scroll, waveform_view::LanePlacement::Bottom};

std::uint64_t regionView(std::uint64_t view, waveform_view::LanePlacement placement);

std::uint64_t draggedView(std::uint64_t view);

class GuiApp::SignalLanes {
 public:
  explicit SignalLanes(const WaveformFrame& frame);

  void updateColumns(const LanesOnScreen& lanes, const TimeAxis& axis) const;
  void uploadColumns(const LanesOnScreen& lanes) const;
  void draw(const LanesOnScreen& lanes, const TimeAxis& axis) const;
  void drawDragged(std::uint32_t lane, float top, float bottom, const TimeAxis& axis) const;

 private:
  struct ChannelLane {
    const waveform_view::PlacedLane& place;
    WaveformRenderer::Lane pass;
  };

  void upload(std::uint64_t view) const;
  waveform_view::LaneColors colorsOf(std::uint32_t lane) const;
  WaveformRenderer::Lane passLane(std::uint32_t lane, float laneTop) const;
  void drawPass(std::span<const ChannelLane> channels, waveform_view::LanePlacement placement) const;
  void drawNoSamples(const LanesOnScreen& lanes) const;
  void drawDenseSpans(const WaveformRenderer::Lane& lane, const TimeAxis& axis) const;
  void drawDots(const WaveformRenderer::Lane& lane, const TimeAxis& axis) const;

  const WaveformFrame& frame_;
  SessionWaveform& waveform_;
};

}
