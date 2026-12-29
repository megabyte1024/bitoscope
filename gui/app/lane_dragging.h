/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <bracket.h>
#include <lane_display.h>
#include <lane_order.h>

#include <optional>

#include "decoder_lanes.h"
#include "lane_headers.h"
#include "signal_lanes.h"
#include "waveform_frame.h"

namespace bitoscope::gui {

class GuiApp::LaneDragging {
 public:
  LaneDragging(const WaveformFrame& frame, const LanesOnScreen& lanes);

  void drawBrackets() const;
  void dragOrDrop(LaneHeaders& headers, DecoderLanes& decoders, const SignalLanes& signals, const TimeAxis& axis);

 private:
  waveform_view::BracketLane bracketLaneOf(waveform_view::LaneKey key, float anchor,
                                           const waveform_view::BracketRect& clip) const;
  void end();
  void drawDropZone(waveform_view::LanePlacement placement, double top, double height, const char* label) const;
  const waveform_view::DisplayedLane* draggedLane() const;
  void drawDraggedLane(const waveform_view::DisplayedLane& lane, LaneHeaders& headers, DecoderLanes& decoders,
                       const SignalLanes& signals, const TimeAxis& axis) const;
  void drawInsertionLine(double y) const;
  void scrollAtEdge() const;

  const WaveformFrame& frame_;
  const LanesOnScreen& lanes_;
  SessionWaveform& waveform_;
  const double pointerY_;
  const std::optional<waveform_view::DraggedLanePlace> place_;
};

}
