/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <lanes_on_screen.h>
#include <pulse_measurement.h>

#include "waveform_frame.h"

namespace bitoscope::gui {

class GuiApp::WaveformOverlays {
 public:
  WaveformOverlays(const WaveformFrame& frame, const LanesOnScreen& lanes, const TimeAxis& axis);

  void drawCursors() const;
  void drawMarkers() const;
  void drawCurrentMatch() const;
  void drawPointerLine(const TracesPointer& pointer) const;
  void drawTrim() const;
  void drawPulse(const TracesPointer& pointer) const;

 private:
  void lineBelowFlag(float x, ImU32 color, float thickness) const;
  bool inView(float x) const;
  const waveform_view::PlacedLane* waveUnderPointer() const;
  void drawDimensions(const waveform_view::PulseMeasurement& pulse, float laneTop) const;

  const WaveformFrame& frame_;
  const LanesOnScreen& lanes_;
  const TimeAxis& axis_;
};

}
