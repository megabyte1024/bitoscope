/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <marker_list.h>
#include <popup.h>

#include "gui_app.h"
#include "session_waveform.h"

namespace bitoscope::gui {

void openMarkerRename(SessionWaveform& waveform, waveform_view::MarkerId id, gui_popup::Owner popupOwner);

class GuiApp::WaveformPopups {
 public:
  WaveformPopups(GuiApp& app, gui_session::SessionId sessionId, SessionUi& ui);

  void draw();

 private:
  void drawPinMenu();
  void drawLaneMenu();
  bool drawRowMenu();
  bool drawSignalMenu();
  void drawMarkerMenu();
  void drawMarkerRename();
  void drawChannelColor();
  void drawDecoderColor();
  bool rowFormatItems();

  GuiApp& app_;
  const gui_session::SessionId sessionId_;
  const gui_popup::Owner popupOwner_;
  SessionUi& ui_;
  SessionWaveform& waveform_;
  const bool dark_;
};

}
