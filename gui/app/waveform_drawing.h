/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <find_matches.h>

#include <optional>

#include "lane_headers.h"
#include "waveform_frame.h"
#include "waveform_input.h"

namespace bitoscope::gui {

class GuiApp::WaveformDrawing {
 public:
  explicit WaveformDrawing(const WaveformFrame& frame);

  void draw();

 private:
  std::optional<gui_decode::FindMatch> placeView() const;
  ShownTime drawLanes(const std::optional<gui_decode::FindMatch>& reveal, const RulerPointer& ruler);
  LanesOnScreen placeLanes(const std::optional<gui_decode::FindMatch>& reveal) const;
  void drawBackgrounds(const LanesOnScreen& lanes) const;
  void drawGridBetweenDecoders(const LanesOnScreen& lanes, const ShownTime& time) const;
  void drawStackRules(const LanesOnScreen& lanes) const;
  void endNameEdit(const LaneHeaders& headers) const;
  void commitDecoderNameNowThatLanesAreDrawn(const std::optional<TypedDecoderName>& typed) const;
  void drawRuler(const ShownTime& time, const RulerPointer& pointer) const;
  void drawRulerFlags(const TimeAxis& axis, const RulerPointer& pointer) const;
  void drawSampleRate() const;

  const WaveformFrame& frame_;
  SessionWaveform& waveform_;
  WaveformInput input_;
};

}
