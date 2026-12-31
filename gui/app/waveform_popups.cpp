/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_popups.h"

#include <channel_names.h>
#include <color_choice.h>
#include <decoder_config.h>
#include <default_channel_colors.h>
#include <lane_display.h>
#include <lane_header.h>
#include <lane_order.h>
#include <row_data_format.h>
#include <text_field.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "color_popup.h"
#include "tr.h"

namespace bitoscope::gui {

namespace {

namespace wv = waveform_view;
namespace gc = gui_capture;
namespace gd = gui_decode;

constexpr std::array<decode::DataFormat, 3> kDataFormats{decode::DataFormat::Hex, decode::DataFormat::Dec,
                                                         decode::DataFormat::Ascii};

const char* dataFormatLabel(decode::DataFormat format) {
  switch (format) {
  case decode::DataFormat::Dec:
    return tr("Dec");
  case decode::DataFormat::Ascii:
    return tr("ASCII");
  case decode::DataFormat::Hex:
    break;
  }
  return tr("Hex");
}

}

void openMarkerRename(SessionWaveform& waveform, wv::MarkerId id, gui_popup::Owner popupOwner) {
  const wv::Marker* marker = waveform.markers.find(id);
  if (marker == nullptr) {
    return;
  }
  waveform.renamingMarker = id;
  const std::size_t n = (std::min)(marker->name.size(), waveform.renameBuffer.size() - 1);
  std::copy(marker->name.begin(), marker->name.begin() + static_cast<std::ptrdiff_t>(n), waveform.renameBuffer.begin());
  waveform.renameBuffer[n] = '\0';
  waveform.renameFocusPending = true;
  gui_popup::open("marker_rename", popupOwner);
}

GuiApp::WaveformPopups::WaveformPopups(GuiApp& app, gui_session::SessionId sessionId, SessionUi& ui)
    : app_(app),
      sessionId_(sessionId),
      popupOwner_{sessionId},
      ui_(ui),
      waveform_(*ui.waveform),
      dark_(app.look_.dark()) {}

void GuiApp::WaveformPopups::draw() {
  drawPinMenu();
  drawLaneMenu();
  const bool rowMenuTrims = drawRowMenu();
  const bool signalMenuTrims = drawSignalMenu();
  if (!rowMenuTrims && !signalMenuTrims) {
    waveform_.trimPoint.reset();
    waveform_.trimHovered.reset();
  }
  drawMarkerMenu();
  drawMarkerRename();
  drawChannelColor();
  drawDecoderColor();
}

void GuiApp::WaveformPopups::drawPinMenu() {
  if (!gui_popup::begin("lane_pin_menu", popupOwner_)) return;
  const std::optional<wv::LanePlacement> placement =
    waveform_.laneMenuKey ? ui_.laneOrder.placementOfKey(*waveform_.laneMenuKey) : std::nullopt;
  if (placement) {
    const wv::LaneKey key = *waveform_.laneMenuKey;
    if (ImGui::MenuItem(tr("Pin to top"), nullptr, false, *placement != wv::LanePlacement::Top)) {
      app_.applyLaneAction(ui_, wv::pinLaneTo(ui_.laneOrder, key, wv::PinSide::Top));
    }
    if (ImGui::MenuItem(tr("Pin to bottom"), nullptr, false, *placement != wv::LanePlacement::Bottom)) {
      app_.applyLaneAction(ui_, wv::pinLaneTo(ui_.laneOrder, key, wv::PinSide::Bottom));
    }
    if (ImGui::MenuItem(tr("Unpin"), nullptr, false, *placement != wv::LanePlacement::Scroll)) {
      app_.applyLaneAction(ui_, wv::unpinLane(ui_.laneOrder, key));
    }
  } else {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

bool GuiApp::WaveformPopups::rowFormatItems() {
  if (!waveform_.rowFormatTarget) return false;
  const auto& [decoderId, row] = *waveform_.rowFormatTarget;
  const auto config = std::ranges::find(ui_.decoders, decoderId, &gd::DecoderConfig::id);
  if (config == ui_.decoders.end()) return false;
  const decode::DataFormat current = config->rowDataFormat(row);
  for (const decode::DataFormat choice : kDataFormats) {
    if (ImGui::MenuItem(dataFormatLabel(choice), nullptr, current == choice) && config->setRowDataFormat(row, choice)) {
      ui_.capture.markDecodersEdited();
    }
  }
  return true;
}

void GuiApp::WaveformPopups::drawLaneMenu() {
  if (!gui_popup::begin("lane_header_menu", popupOwner_)) return;
  if (waveform_.headerMenuLane && waveform_.headerMenuLane->kind == wv::LaneKind::Channel &&
      ImGui::MenuItem(tr("Rename channel"))) {
    gui_lane_header::beginNameEdit(
      waveform_.nameEdit, *waveform_.headerMenuLane,
      gc::shownChannelName(ui_.channelUserNames, ui_.channelNames, waveform_.headerMenuChannel));
  }
  if (rowFormatItems()) {
    ImGui::Separator();
  }
  if (ImGui::MenuItem(tr("Reset lane order"))) {
    app_.resetLaneOrder(ui_);
  }
  ImGui::EndPopup();
}

bool GuiApp::WaveformPopups::drawRowMenu() {
  if (!gui_popup::begin("row_format_menu", popupOwner_)) return false;
  app_.itemMenuItems(sessionId_, ui_);
  const bool formats = rowFormatItems();
  const bool offersTrim = waveform_.trimPoint.has_value();
  if (offersTrim) {
    if (formats) {
      ImGui::Separator();
    }
    app_.trimMenuItems(sessionId_, ui_);
  } else if (!formats && !waveform_.itemTake) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  return offersTrim;
}

bool GuiApp::WaveformPopups::drawSignalMenu() {
  if (!gui_popup::begin("trace_menu", popupOwner_)) {
    if (ui_.placeTake) {
      ui_.placeTake->menuClosed();
    }
    return false;
  }
  app_.triggerMenuItems(ui_, std::exchange(waveform_.menuOpenedByKey, false));
  app_.trimMenuItems(sessionId_, ui_);
  ImGui::EndPopup();
  return true;
}

void GuiApp::WaveformPopups::drawMarkerMenu() {
  if (!gui_popup::begin("marker_context", popupOwner_)) return;
  if (waveform_.contextMarker) {
    const wv::MarkerId id = *waveform_.contextMarker;
    if (ImGui::MenuItem(tr("Delete"))) {
      waveform_.markers.remove(id);
      waveform_.contextMarker.reset();
      ui_.capture.markViewEdited();
      if (waveform_.selectedMarker == id) {
        waveform_.selectedMarker.reset();
      }
    }
    if (ImGui::MenuItem(tr("Delete all")) && waveform_.markers.removeAll()) {
      waveform_.contextMarker.reset();
      waveform_.selectedMarker.reset();
      ui_.capture.markViewEdited();
    }
    if (ImGui::MenuItem(tr("Rename"))) {
      openMarkerRename(waveform_, id, popupOwner_);
    }
  }
  ImGui::EndPopup();
}

void GuiApp::WaveformPopups::drawMarkerRename() {
  if (!gui_popup::begin("marker_rename", popupOwner_)) return;
  ImGui::TextUnformatted(tr("Marker name"));
  if (waveform_.renameFocusPending) {
    ImGui::SetKeyboardFocusHere();
    waveform_.renameFocusPending = false;
  }
  const bool submitted =
    gui_text_field::committedInputText("##marker_name", waveform_.renameBuffer.data(), waveform_.renameBuffer.size(),
                                       ImGuiInputTextFlags_AutoSelectAll) != gui_text_field::Commit::None;
  ImGui::SameLine();
  const bool clickedOk = ImGui::Button(tr("Rename"));
  if ((submitted || clickedOk) && waveform_.renamingMarker &&
      waveform_.markers.rename(*waveform_.renamingMarker, waveform_.renameBuffer.data())) {
    ui_.capture.markViewEdited();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

void GuiApp::WaveformPopups::drawChannelColor() {
  if (!gui_popup::begin("channel_color_picker", popupOwner_)) return;
  if (waveform_.colorPickerChannel && *waveform_.colorPickerChannel < ui_.channelColors.size()) {
    const std::uint32_t channel = *waveform_.colorPickerChannel;
    ImGui::TextUnformatted(tr("Channel color"));
    const bool clickedReset = colorChoiceBody(
      waveform_.colorDraft,
      [&](wv::ColorChoice choice) {
        ui_.channelColors[channel] = choice;
        ui_.capture.markViewEdited();
      },
      gc::canResetChannelColor(ui_.channelColors, ui_.channelDefaultColors, channel), "channel_color/reset",
      tr("Restore default color of channel"), dark_);
    if (clickedReset && gc::resetChannelColor(ui_.channelColors, ui_.channelDefaultColors, channel)) {
      ui_.capture.markViewEdited();
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::EndPopup();
}

void GuiApp::WaveformPopups::drawDecoderColor() {
  if (!gui_popup::begin("decoder_color_picker", popupOwner_)) return;
  const auto config = std::ranges::find_if(ui_.decoders, [&](const gd::DecoderConfig& candidate) {
    return waveform_.colorPickerDecoder && candidate.id() == *waveform_.colorPickerDecoder;
  });
  if (config != ui_.decoders.end()) {
    DecoderSettingsChange change;
    ImGui::TextUnformatted(tr("Decoder color"));
    const bool clickedReset = colorChoiceBody(
      waveform_.colorDraft,
      [&](wv::ColorChoice choice) {
        if (config->color() != choice) {
          config->setColor(choice);
          change.presentation = true;
        }
      },
      config->color().has_value(), "decoder_color/reset", tr("Restore default color of decoder"), dark_);
    if (clickedReset && config->color()) {
      config->setColor(std::nullopt);
      change.presentation = true;
      ImGui::CloseCurrentPopup();
    }
    app_.applyDecoderSettingsChange(sessionId_, ui_, change);
  } else {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

}
