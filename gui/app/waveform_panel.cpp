/*
 * SPDX-License-Identifier: MIT
 */

#include <imgui.h>

#include <capture_trim.h>
#include <decoder_chain_config.h>
#include <frame_probe.h>
#include <interaction.h>
#include <lane_display.h>
#include <lane_order.h>
#include <lane_pin_side.h>
#include <numbers_as_text.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gui_app.h"
#include "platform_services.h"
#include "session_waveform.h"
#include "signal_lanes.h"
#include "tr.h"
#include "waveform_drawing.h"
#include "waveform_frame.h"
#include "waveform_popups.h"
#include "waveform_renderer.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

namespace wv = waveform_view;
namespace gc = gui_capture;
namespace gd = gui_decode;

void drawCentredText(const char* text, bool problem, bool dark) {
  const ImVec2 size = ImGui::CalcTextSize(text);
  ImGui::SetCursorPos(ImVec2((std::max)(0.0f, (ImGui::GetWindowWidth() - size.x) * 0.5f),
                             (ImGui::GetWindowHeight() - size.y) * 0.5f));
  if (problem) {
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
  } else {
    ImGui::TextDisabled("%s", text);
  }
}

}

void GuiApp::retireWaveform(SessionUi& ui) {
  if (!ui.waveform) {
    return;
  }
  if (WaveformRenderer* renderer = platform_.waveformRenderer()) {
    for (const wv::LanePlacement placement : kPlacements) {
      renderer->release(regionView(ui.waveform->view, placement));
    }
    renderer->release(draggedView(ui.waveform->view));
  }
  ui.waveform.reset();
}

void GuiApp::applyLaneAction(SessionUi& ui, const wv::LaneActionResult& result) {
  if (result.changed) {
    ui.capture.markViewEdited();
  }
  if (result.record) {
    const std::optional<wv::PinSide> tabBefore = ui.lanePinSide;
    const wv::PinSide guiBefore = prefs_.lanePinSide;
    gui_prefs::recordLanePinned(*result.record, ui.lanePinSide, prefs_.lanePinSide);
    if (ui.lanePinSide != tabBefore || prefs_.lanePinSide != guiBefore) {
      savePreferencesNow();
    }
  }
}

bool GuiApp::hasLanes(const SessionUi& ui) {
  return ui.waveform != nullptr && ui.waveform->sources.source() != nullptr && ui.waveform->sources.source()->channelCount() > 0;
}

void GuiApp::resetLaneOrder(SessionUi& ui) {
  if (!hasLanes(ui)) {
    return;
  }
  std::vector<std::uint32_t> channels = ui.waveform->sources.laneDevice();
  for (const wv::LaneEntry& entry : ui.laneOrder.entries()) {
    if (entry.key.kind == wv::LaneKind::Channel) {
      channels.push_back(entry.key.index);
    }
  }
  const std::vector<std::size_t> decoderOrder = gd::laneOrder(ui.decoders);
  wv::LaneOrder reset = wv::defaultLaneOrder(channels, decoderOrder);
  if (reset != ui.laneOrder) {
    ui.laneOrder = std::move(reset);
    ui.capture.markViewEdited();
  }
}

void GuiApp::waveformCommand(SessionUi& ui, wv::ViewCommand command, double anchorPixelX) {
  SessionWaveform* waveformPtr = ui.waveform.get();
  if (waveformPtr == nullptr || !waveformPtr->sources.source() || !waveformPtr->viewport) {
    return;
  }
  SessionWaveform& waveform = *waveformPtr;
  const std::uint64_t total = waveform.sources.source()->sampleCount();
  if (command == wv::ViewCommand::ToggleCursors) {
    if (!waveform.showCursors && !wv::canPlaceMarkersAndCursors(total)) {
      return;
    }
    waveform.showCursors = !waveform.showCursors;
    if (waveform.showCursors && !waveform.cursors) {
      waveform.cursors = wv::defaultCursors(*waveform.viewport, total);
    }
    ui.capture.markViewEdited();
    return;
  }
  wv::applyCommand(*waveform.viewport, command, anchorPixelX, viewTotalOf(waveform.sources, total));
}

void GuiApp::trimMenuItems(gui_session::SessionId id, SessionUi& ui) {
  SessionWaveform& waveform = *ui.waveform;
  waveform.trimHovered.reset();
  if (!waveform.trimPoint) {
    return;
  }
  const std::uint64_t at = *waveform.trimPoint;
  const auto& kept = ui.capture.kept();
  const auto deletes = [&](gc::TrimSide side) {
    return kept && !runsOrRepeats(ui) && !ui.nextShown.pending() && !ui.capture.saving() &&
           gc::extentAfterTrim(kept->extent, side, at).has_value();
  };
  const bool deletesBefore = deletes(gc::TrimSide::Before);
  if (ImGui::MenuItem(tr("Trim before"), nullptr, false, deletesBefore)) {
    trimCapture(id, ui, gc::TrimSide::Before, at);
    return;
  }
  if (deletesBefore && ImGui::IsItemHovered()) {
    waveform.trimHovered = gc::TrimSide::Before;
  }
  const bool deletesAfter = deletes(gc::TrimSide::After);
  if (ImGui::MenuItem(tr("Trim after"), nullptr, false, deletesAfter)) {
    trimCapture(id, ui, gc::TrimSide::After, at);
    return;
  }
  if (deletesAfter && ImGui::IsItemHovered()) {
    waveform.trimHovered = gc::TrimSide::After;
  }
}

void GuiApp::trimCapture(gui_session::SessionId id, SessionUi& ui, gc::TrimSide side, std::uint64_t at) {
  SessionWaveform& waveform = *ui.waveform;
  waveform.trimPoint.reset();
  waveform.trimHovered.reset();
  const gui_session::Session* session = sessions_.find(id);
  const std::string name = session != nullptr ? session->name : std::to_string(id);
  const std::uint64_t held = ui.capture.kept() ? ui.capture.kept()->extent.count : 0;
  if (const auto trimmed = ui.capture.trim(side, at); !trimmed) {
    logger_.logf(log::LogLevel::warning, "capture", "{}: no samples deleted: {}", name, trimmed.error());
    return;
  }
  ui.repeat = gc::RepeatRun{};
  const std::uint64_t remain = ui.capture.kept()->extent.count;
  const std::uint64_t first = side == gc::TrimSide::Before ? at : 0;
  if (waveform.markers.trim(first, remain)) {
    if (waveform.selectedMarker && waveform.markers.find(*waveform.selectedMarker) == nullptr) {
      waveform.selectedMarker.reset();
    }
    if (waveform.contextMarker && waveform.markers.find(*waveform.contextMarker) == nullptr) {
      waveform.contextMarker.reset();
    }
  }
  if (waveform.cursors) {
    waveform.cursors = wv::cursorsAfterTrim(*waveform.cursors, first, remain);
    if (!waveform.cursors) {
      waveform.showCursors = false;
    }
  }
  if (waveform.viewport) {
    waveform.viewport->keepAfterTrim(first, remain);
  }
  logger_.logf(log::LogLevel::info, "capture", "{}: {} samples {} sample {} deleted; {} remain", name,
               display_text::withThousands(held - remain), side == gc::TrimSide::Before ? "before" : "from",
               display_text::withThousands(at), display_text::withThousands(remain));
  runDecodersForSession(id, ui);
}

float GuiApp::waveformToolbarWidth() const {
  constexpr float kButtons = 5.0f;
  return look_.iconButtonWidth() * kButtons + ImGui::GetStyle().ItemSpacing.x * (kButtons - 1.0f);
}

void GuiApp::drawWaveformToolbar(SessionUi& ui) {
  SessionWaveform* waveform = ui.waveform.get();
  const bool ready = waveform != nullptr && waveform->sources.source() && waveform->viewport;
  const double centre = ready ? waveform->viewport->widthPixels() * 0.5 : 0.0;
  nextToolbarGroup(waveformToolbarWidth());
  ImGui::BeginDisabled(!ready);
  if (look_.iconButton("zoom_in", Icon::ZoomIn, tr("Zoom in (+)"))) {
    waveformCommand(ui, wv::ViewCommand::ZoomIn, centre);
  }
  ImGui::SameLine();
  if (look_.iconButton("zoom_out", Icon::ZoomOut, tr("Zoom out (-)"))) {
    waveformCommand(ui, wv::ViewCommand::ZoomOut, centre);
  }
  ImGui::SameLine();
  if (look_.iconButton("zoom_fit", Icon::ZoomFit, tr("Zoom to fit (F)"))) {
    waveformCommand(ui, wv::ViewCommand::ZoomToFit, centre);
  }
  ImGui::SameLine();
  if (look_.iconButton("zoom_1to1", Icon::Zoom1to1, tr("Zoom 1:1, one sample per pixel (0)"))) {
    waveformCommand(ui, wv::ViewCommand::Zoom1to1, centre);
  }
  ImGui::SameLine();
  const bool shown = ready && waveform->showCursors;
  const bool cursorsDisabled = ready && !shown && !wv::canPlaceMarkersAndCursors(waveform->sources.source()->sampleCount());
  ImGui::BeginDisabled(cursorsDisabled);
  constexpr bool mirrored = false;
  if (look_.iconButton("cursors", Icon::Cursors, shown ? tr("Hide cursors (C)") : tr("Show cursors (C)"),
                 mirrored, shown)) {
    waveformCommand(ui, wv::ViewCommand::ToggleCursors, centre);
  }
  ImGui::EndDisabled();
  ImGui::EndDisabled();
}

void GuiApp::drawWaveform(gui_session::SessionId sessionId, SessionUi& ui, float headerWidthWanted, float width,
                          float tracesMinimum, float below) {
  BITOSCOPE_DRAW_PART(waveformPart, frameProbe_, Prologue);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::BeginChild("waveform", ImVec2(width, -below), ImGuiChildFlags_None, flags)) {
    if (hasLanes(ui)) {
      const WaveformFrame frame(*this, sessionId, ui, headerWidthWanted, tracesMinimum);
      WaveformDrawing(frame).draw();
      BITOSCOPE_DRAW_PART(popupsPart, frameProbe_, Popups);
      WaveformPopups(*this, sessionId, ui).draw();
    } else if (ui.waveform != nullptr && !ui.waveform->note.empty()) {
      drawCentredText(ui.waveform->note.c_str(), ui.waveform->noteIsProblem, look_.dark());
    } else {
      constexpr bool problem = false;
      drawCentredText(tr("No capture yet"), problem, look_.dark());
    }
  }
  ImGui::EndChild();
}

}
