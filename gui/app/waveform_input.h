/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <marker_list.h>
#include <pointer_grab.h>

#include <optional>

#include "lane_headers.h"
#include "waveform_frame.h"

namespace bitoscope::gui {

class GuiApp::WaveformInput {
 public:
  explicit WaveformInput(const WaveformFrame& frame);

  RulerPointer takeRuler();
  void takeNameDivider(const LanesOnScreen& lanes, const LaneHeaders& headers);
  TracesPointer takeTraces(const RulerPointer& ruler, const LanesOnScreen& lanes);
  void takeMarkerKeys();

  void openSignalMenu(const LanesOnScreen& lanes, const TracesPointer& pointer, bool rowMenuOpened);
  void openLaneMenu(const LanesOnScreen& lanes, const LaneHeaders& headers);

 private:
  void pressRuler(double x, const TimeAxis& axis);
  void dragOnRuler(double x);
  void answerRulerClicks(double x);
  std::optional<waveform_view::MarkerId> markerFlagUnderPointer(const TimeAxis& axis) const;
  bool overCursorFlag(const TimeAxis& axis) const;
  waveform_view::GrabTarget lineAt(double x) const;

  void pressTraces(double x);
  void dragTraces(double x);
  void addMarkerByDoubleClick();
  void shapeOverTraces(const TracesPointer& pointer) const;
  bool overWidthLabel() const;
  void moveLanesAndTime(const TracesPointer& pointer, bool overTime);
  void takeViewKeys(const TracesPointer& pointer, bool overTime);

  void showSignalMenu(const LanesOnScreen& lanes, const TracesPointer& pointer, bool byKey);

  const WaveformFrame& frame_;
  SessionWaveform& waveform_;
};

}
