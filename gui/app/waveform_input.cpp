/*
 * SPDX-License-Identifier: MIT
 */

#include "waveform_input.h"

#include <decoder_lane_model.h>
#include <double_click_marker.h>
#include <interaction.h>
#include <lane_layout.h>
#include <lane_name_width.h>
#include <popup.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "waveform_popups.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gd = gui_decode;

namespace {

struct KeyBinding {
  ImGuiKey imgui;
  wv::ViewKey view;
};
constexpr std::array<KeyBinding, 10> kKeys{{
  {ImGuiKey_Equal, wv::ViewKey::Equal},
  {ImGuiKey_Minus, wv::ViewKey::Minus},
  {ImGuiKey_KeypadAdd, wv::ViewKey::KeypadAdd},
  {ImGuiKey_KeypadSubtract, wv::ViewKey::KeypadSubtract},
  {ImGuiKey_Keypad0, wv::ViewKey::Keypad0},
  {ImGuiKey_0, wv::ViewKey::Digit0},
  {ImGuiKey_F, wv::ViewKey::F},
  {ImGuiKey_C, wv::ViewKey::C},
  {ImGuiKey_LeftArrow, wv::ViewKey::LeftArrow},
  {ImGuiKey_RightArrow, wv::ViewKey::RightArrow},
}};

wv::KeyModifiers modifiers(const ImGuiIO& io) {
  return wv::KeyModifiers{.ctrl = io.KeyCtrl, .shift = io.KeyShift, .alt = io.KeyAlt, .super = io.KeySuper};
}

wv::FlagRect toFlagRect(const ImRect& r) { return wv::FlagRect{r.Min.x, r.Min.y, r.Max.x, r.Max.y}; }

}

GuiApp::WaveformInput::WaveformInput(const WaveformFrame& frame) : frame_(frame), waveform_(frame.waveform) {}

wv::GrabTarget GuiApp::WaveformInput::lineAt(double x) const {
  return wv::grabAtPixel(waveform_.markers, frame_.cursorsAtStart, frame_.cursorsGrabbable, frame_.view(), x,
                         frame_.grabWidth());
}

RulerPointer GuiApp::WaveformInput::takeRuler() {
  const WaveformPlaces& places = frame_.places;
  ImGui::SetCursorScreenPos(ImVec2(places.tracesLeft, places.rulerTop));
  ImGui::InvisibleButton("ruler", ImVec2(places.tracesWidth, frame_.sizes.ruler));
  RulerPointer pointer{ImGui::IsItemHovered(), ImGui::IsItemActive(), {}};
  const double x = static_cast<double>(ImGui::GetIO().MousePos.x - places.tracesLeft);
  const TimeAxis axis = frame_.axis();
  if (ImGui::IsItemActivated() && ImGui::IsMousePosValid()) {
    pressRuler(x, axis);
  }
  if (pointer.active) {
    dragOnRuler(x);
  }
  if (ImGui::IsItemDeactivated() && waveform_.grab.selectsMarkerOnRelease(waveform_.rulerPressDragged)) {
    waveform_.selectedMarker = waveform_.grab.marker();
  }
  if (pointer.hovered) {
    answerRulerClicks(x);
    pointer.flag = markerFlagUnderPointer(axis);
  }
  const wv::PointerShape shape =
    wv::rulerPointerShape(waveform_.grab, pointer.flag.has_value(), pointer.hovered && overCursorFlag(axis),
                          pointer.hovered && lineAt(x).kind != wv::GrabKind::None);
  if (shape == wv::PointerShape::ResizeEW) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  } else if (shape == wv::PointerShape::Arrow) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
  }
  return pointer;
}

void GuiApp::WaveformInput::pressRuler(double x, const TimeAxis& axis) {
  const float em = frame_.sizes.em;
  const float flagTop = frame_.places.flagTop;
  const std::vector<std::string> labels = wv::markerLabels(waveform_.markers, waveform_.selectedMarker, std::nullopt,
                                                           frame_.source.sampleRateMilliHz());
  const std::vector<wv::Marker>& markers = waveform_.markers.markers();
  std::vector<wv::RulerFlagCandidate> candidates;
  candidates.reserve(markers.size() + 2);
  for (std::size_t i = 0; i < markers.size(); ++i) {
    const float at = std::round(axis.x(markers[i].sample));
    candidates.push_back(wv::RulerFlagCandidate{wv::GrabKind::Marker, markers[i].id, at,
                                                toFlagRect(markerFlagRect(at, flagTop, labels[i], em))});
  }
  if (frame_.cursorsGrabbable) {
    const auto addCursor = [&](wv::GrabKind kind, std::uint64_t sample) {
      const float at = std::round(axis.x(sample));
      candidates.push_back(wv::RulerFlagCandidate{kind, 0, at, toFlagRect(cursorFlagRect(at, flagTop, em))});
    };
    addCursor(wv::GrabKind::CursorFirst, frame_.cursorsAtStart.first());
    addCursor(wv::GrabKind::CursorSecond, frame_.cursorsAtStart.second());
  }
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const wv::GrabTarget grabbed = wv::rulerPressTarget(
    candidates, static_cast<double>(mouse.x), static_cast<double>(mouse.y), static_cast<double>(frame_.places.rulerTop),
    static_cast<double>(frame_.places.rulerBottom), frame_.grabWidth(), lineAt(x));
  waveform_.grab.begin(grabbed, x, frame_.cursorsAtStart);
  waveform_.rulerPressDragged = false;
}

void GuiApp::WaveformInput::dragOnRuler(double x) {
  const bool dragging = ImGui::IsMouseDragging(ImGuiMouseButton_Left);
  if (ImGui::IsMousePosValid() &&
      waveform_.grab.dragTo(waveform_.markers, waveform_.cursors, frame_.view(), x, frame_.total,
                            waveform_.rulerPressDragged || dragging) == wv::DragOutcome::Moved) {
    frame_.ui.capture.markViewEdited();
  }
  if (dragging) {
    waveform_.rulerPressDragged = true;
    if (waveform_.grab.marker()) {
      waveform_.selectedMarker = waveform_.grab.marker();
    }
  }
}

void GuiApp::WaveformInput::answerRulerClicks(double x) {
  const auto markerHere = [&] { return wv::markerUnderPixel(waveform_.markers, frame_.view(), x, frame_.grabWidth()); };
  if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    const wv::DoubleClickPress press{wv::PointerRegion::Ruler, x, ImGui::GetMouseClickedCount(ImGuiMouseButton_Left)};
    if (const auto hit = markerHere()) {
      openMarkerRename(waveform_, *hit, frame_.popupOwner);
    } else if (const auto at = wv::markerForDoubleClick(press, frame_.view(), frame_.total)) {
      waveform_.markers.add(*at);
      frame_.ui.capture.markViewEdited();
    }
  }
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    if (const auto hit = markerHere()) {
      waveform_.contextMarker = hit;
      gui_popup::open("marker_context", frame_.popupOwner);
    }
  }
}

std::optional<wv::MarkerId> GuiApp::WaveformInput::markerFlagUnderPointer(const TimeAxis& axis) const {
  if (!ImGui::IsMousePosValid()) return std::nullopt;
  const std::vector<std::string> labels = wv::markerLabels(waveform_.markers, waveform_.selectedMarker, std::nullopt,
                                                           frame_.source.sampleRateMilliHz());
  const std::vector<wv::Marker>& markers = waveform_.markers.markers();
  for (std::size_t i = 0; i < markers.size(); ++i) {
    const float at = std::round(axis.x(markers[i].sample));
    if (markerFlagRect(at, frame_.places.flagTop, labels[i], frame_.sizes.em).Contains(ImGui::GetIO().MousePos)) {
      return markers[i].id;
    }
  }
  return std::nullopt;
}

bool GuiApp::WaveformInput::overCursorFlag(const TimeAxis& axis) const {
  if (!ImGui::IsMousePosValid() || !waveform_.showCursors || !waveform_.cursors) return false;
  const auto overFlagOf = [&](std::uint64_t sample) {
    return cursorFlagRect(std::round(axis.x(sample)), frame_.places.flagTop, frame_.sizes.em)
      .Contains(ImGui::GetIO().MousePos);
  };
  return overFlagOf(waveform_.cursors->first()) || overFlagOf(waveform_.cursors->second());
}

void GuiApp::WaveformInput::takeNameDivider(const LanesOnScreen& lanes, const LaneHeaders& headers) {
  GuiApp& app = frame_.app;
  std::int32_t& nameWidth = app.prefs_.laneNameWidthCentiEm;
  const float mouseX = ImGui::GetIO().MousePos.x;
  const float em = frame_.sizes.em;
  const float widest = frame_.places.namesWidest;
  const float width = kNameDividerWidth * frame_.scale;
  const float left = frame_.places.tracesLeft - width;
  ImGui::SetCursorScreenPos(ImVec2(left, lanes.top));
  ImGui::InvisibleButton("laneNameDivider", ImVec2(width, (std::max)(1.0f, lanes.bottom - lanes.top)));
  const bool active = ImGui::IsItemActive();
  const bool hovered = ImGui::IsItemHovered() && !waveform_.laneDrag.dragged;
  if (hovered || active) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    const float x = std::floor(frame_.places.tracesLeft - width * 0.5f);
    verticalLine(ImGui::GetWindowDrawList(), x + 0.5f, lanes.top + 0.5f, lanes.bottom + 0.5f,
                 ImGui::GetColorU32(active ? ImGuiCol_SeparatorActive : ImGuiCol_SeparatorHovered),
                 (std::max)(1.0f, frame_.scale));
  }
  if (!ImGui::IsMousePosValid()) return;
  if (ImGui::IsItemActivated()) {
    app.laneDividerPressX_ = mouseX;
    app.laneDividerPressCentiEm_ = nameWidth;
  }
  if (active) {
    nameWidth =
      gui_prefs::laneNameWidthDragged(app.laneDividerPressCentiEm_, em, app.laneDividerPressX_, mouseX, widest);
  }
  if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    nameWidth = gui_prefs::laneNameWidthFromPixels(headers.fittedWidth(), em, widest);
    app.laneDividerPressX_ = mouseX;
    app.laneDividerPressCentiEm_ = nameWidth;
  }
}

TracesPointer GuiApp::WaveformInput::takeTraces(const RulerPointer& ruler, const LanesOnScreen& lanes) {
  ImGui::SetCursorScreenPos(ImVec2(frame_.places.tracesLeft, lanes.top));
  ImGui::InvisibleButton("traces", ImVec2(frame_.places.tracesWidth, (std::max)(1.0f, lanes.bottom - lanes.top)));
  TracesPointer pointer;
  pointer.hovered = ImGui::IsItemHovered();
  pointer.active = ImGui::IsItemActive();
  pointer.resting = pointer.hovered && !pointer.active && !frame_.lanes.dragging && ImGui::IsMousePosValid();
  pointer.x = static_cast<double>(ImGui::GetIO().MousePos.x - frame_.places.tracesLeft);

  if (ImGui::IsItemActivated() && ImGui::IsMousePosValid()) {
    pressTraces(pointer.x);
  }
  const wv::PointerGrab pressGrab = waveform_.grab;
  if (pointer.active) {
    dragTraces(pointer.x);
  }
  if (!ruler.active && !pointer.active) {
    waveform_.grab.release();
  }
  if (ImGui::IsItemDeactivated() && pressGrab.selectsMarkerOnRelease(waveform_.tracesPressDragged)) {
    waveform_.selectedMarker = pressGrab.marker();
  }
  if (ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    addMarkerByDoubleClick();
  }
  shapeOverTraces(pointer);
  const bool overTime = pointer.hovered || ruler.hovered;
  moveLanesAndTime(pointer, overTime);
  takeViewKeys(pointer, overTime);
  return pointer;
}

void GuiApp::WaveformInput::pressTraces(double x) {
  waveform_.grabbedSample = frame_.view().pixelToSample(x);
  waveform_.tracesPreviousPressDragged = waveform_.tracesPressDragged;
  waveform_.tracesPressDragged = false;
  waveform_.panScrollAtPress = static_cast<double>(ImGui::GetScrollY());
  waveform_.panPressY = static_cast<double>(ImGui::GetIO().MousePos.y);
  waveform_.grab.begin(
    wv::tracesPressTarget(lineAt(x), frame_.cursorsGrabbable, frame_.cursorsGrabbable && overWidthLabel()), x,
    frame_.cursorsAtStart);
  waveform_.tracesPressClicks = ImGui::GetMouseClickedCount(ImGuiMouseButton_Left);
  waveform_.tracesPressOnLine = waveform_.grab.active();
}

void GuiApp::WaveformInput::dragTraces(double x) {
  if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
    waveform_.tracesPressDragged = true;
    if (waveform_.grab.marker()) {
      waveform_.selectedMarker = waveform_.grab.marker();
    }
  }
  if (!ImGui::IsMousePosValid()) return;
  const wv::DragOutcome dragged = waveform_.grab.dragTo(waveform_.markers, waveform_.cursors, frame_.view(), x,
                                                        frame_.total, waveform_.tracesPressDragged);
  if (dragged == wv::DragOutcome::Moved) {
    frame_.ui.capture.markViewEdited();
  } else if (dragged == wv::DragOutcome::NotHeld) {
    const double moved = x - frame_.view().sampleToPixel(waveform_.grabbedSample);
    if (moved != 0.0) {
      wv::applyDrag(frame_.view(), moved, frame_.viewTotal);
    }
    ImGui::SetScrollY(static_cast<float>(wv::dragScrollY(waveform_.panScrollAtPress, waveform_.panPressY,
                                                         static_cast<double>(ImGui::GetIO().MousePos.y),
                                                         frame_.lanes.regions.maxScroll)));
  }
}

void GuiApp::WaveformInput::addMarkerByDoubleClick() {
  const ImGuiIO& io = ImGui::GetIO();
  const bool releaseDragged =
    waveform_.tracesPressDragged ||
    io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= io.MouseDragThreshold * io.MouseDragThreshold;
  const wv::DoubleClickPress press{wv::PointerRegion::Traces,
                                   frame_.view().sampleToPixel(waveform_.grabbedSample),
                                   waveform_.tracesPressClicks,
                                   releaseDragged,
                                   waveform_.tracesPreviousPressDragged,
                                   waveform_.tracesPressOnLine};
  if (const auto at = wv::markerForDoubleClick(press, frame_.view(), frame_.total)) {
    waveform_.markers.add(*at);
    frame_.ui.capture.markViewEdited();
  }
}

bool GuiApp::WaveformInput::overWidthLabel() const {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const auto label = frame_.widthLabel(frame_.cursorsAtStart, frame_.axis());
  return label && wv::flagRectContains(label->rect, static_cast<double>(mouse.x), static_cast<double>(mouse.y));
}

void GuiApp::WaveformInput::shapeOverTraces(const TracesPointer& pointer) const {
  const bool overLabel =
    pointer.hovered && ImGui::IsMousePosValid() && frame_.cursorsGrabbable && overWidthLabel();
  const wv::PointerShape shape = wv::tracesPointerShape(
    waveform_.grab, pointer.hovered && (lineAt(pointer.x).kind != wv::GrabKind::None || overLabel),
    pointer.active && ImGui::IsMouseDragging(ImGuiMouseButton_Left));
  if (shape == wv::PointerShape::ResizeEW) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  } else if (shape == wv::PointerShape::Hand) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
}

void GuiApp::WaveformInput::moveLanesAndTime(const TracesPointer& pointer, bool overTime) {
  const ImGuiIO& io = ImGui::GetIO();
  const bool lanesScroll = frame_.lanes.scroll();
  const double maxScroll = frame_.lanes.regions.maxScroll;
  const bool overHeaders = ImGui::IsWindowHovered() && io.MousePos.x < frame_.places.tracesLeft;
  const double nowMs = ImGui::GetTime() * 1000.0;
  const double shownScroll = static_cast<double>(ImGui::GetScrollY());
  const auto glideBy = [&](double lanes) {
    waveform_.laneGlide.addLanes(shownScroll, lanes, static_cast<double>(frame_.sizes.channelLane), maxScroll, nowMs);
  };
  if (overHeaders && io.MouseWheel != 0.0f && lanesScroll) {
    glideBy(-static_cast<double>(io.MouseWheel));
  }
  if (overTime && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)) {
    const wv::WheelMapping mapping =
      frame_.app.prefs_.swapWheelZoomAndScroll ? wv::WheelMapping::CtrlWheelZooms : wv::WheelMapping::WheelZooms;
    const wv::WheelAction wheel = wv::wheelAction(io.MouseWheel, io.MouseWheelH, modifiers(io), mapping);
    wv::applyWheel(frame_.view(), wheel, pointer.x, frame_.viewTotal);
    if (wheel.laneScrollLanes != 0.0 && lanesScroll) {
      glideBy(wheel.laneScrollLanes);
    }
  }
  if (pointer.active) {
    waveform_.laneGlide.stop();
  }
  if (const std::optional<double> glided = waveform_.laneGlide.step(shownScroll, maxScroll, nowMs)) {
    ImGui::SetScrollY(static_cast<float>(*glided));
  }
}

void GuiApp::WaveformInput::takeViewKeys(const TracesPointer& pointer, bool overTime) {
  const ImGuiIO& io = ImGui::GetIO();
  const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  if ((!focused && !overTime) || io.WantTextInput || ImGui::IsAnyItemActive() || waveform_.find.ownsKeys()) {
    return;
  }
  const double anchor = overTime ? pointer.x : frame_.view().widthPixels() * 0.5;
  for (const KeyBinding& key : kKeys) {
    if (ImGui::IsKeyPressed(key.imgui, true)) {
      const wv::ViewCommand command = wv::commandForKey(key.view, modifiers(io));
      if (command != wv::ViewCommand::None) {
        frame_.app.waveformCommand(frame_.ui, command, anchor);
      }
    }
  }
}

void GuiApp::WaveformInput::takeMarkerKeys() {
  const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
  if (!focused || ImGui::GetIO().WantTextInput) return;
  if (waveform_.selectedMarker && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
    waveform_.markers.remove(*waveform_.selectedMarker);
    waveform_.selectedMarker.reset();
    frame_.ui.capture.markViewEdited();
  }
  if (waveform_.selectedMarker &&
      !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
      ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    waveform_.selectedMarker.reset();
  }
}

void GuiApp::WaveformInput::openSignalMenu(const LanesOnScreen& lanes, const TracesPointer& pointer,
                                           bool rowMenuOpened) {
  if (!frame_.trimmable || !pointer.resting) return;
  if (!rowMenuOpened && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    showSignalMenu(lanes, pointer, false);
  }
  const ImGuiIO& io = ImGui::GetIO();
  const bool menuKey = ImGui::IsKeyPressed(ImGuiKey_Menu, false) || ImGui::IsKeyPressed(ImGuiKey_T, false);
  if (menuKey && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeyShift && !waveform_.find.ownsKeys()) {
    showSignalMenu(lanes, pointer, true);
  }
}

void GuiApp::WaveformInput::showSignalMenu(const LanesOnScreen& lanes, const TracesPointer& pointer, bool byKey) {
  SessionUi& ui = frame_.ui;
  const wv::Viewport& view = frame_.view();
  waveform_.trimPoint = wv::cursorSampleAtPixel(view, pointer.x, frame_.total);
  waveform_.trimHovered.reset();
  waveform_.menuOpenedByKey = byKey;
  waveform_.menuOpenedAt = ImGui::GetTime();
  if (ui.placeTake) ui.placeTake->forget();
  const float mouseY = ImGui::GetIO().MousePos.y;
  const auto lane = std::ranges::find_if(lanes.shown, [&](const wv::PlacedLane& shown) {
    return shown.lane.key.kind == wv::LaneKind::Channel && mouseY >= shown.visibleTop() && mouseY < shown.visibleBottom();
  });
  const auto sample = wv::sampleUnderPixel(view, pointer.x, frame_.total);
  if (lane != lanes.shown.end() && sample) {
    const auto sampleAt = [&](double pixel) {
      return static_cast<std::uint64_t>((std::max)(0.0, view.pixelToSample(pixel)));
    };
    const double reach = static_cast<double>(frame_.grabWidth());
    gui_trigger::SignalPlace place;
    place.line.channel = frame_.deviceOf(lane->lane.source);
    place.sample = *sample;
    place.nearFirst = static_cast<std::uint64_t>((std::max)(0.0, std::ceil(view.pixelToSample(pointer.x - reach))));
    place.nearLast = sampleAt(pointer.x + reach);
    place.viewFirst = sampleAt(0.0);
    place.viewEnd = sampleAt(view.widthPixels()) + 1;
    frame_.app.lookAtPlace(ui, place);
  }
  gui_popup::open("trace_menu", frame_.popupOwner);
}

void GuiApp::WaveformInput::openLaneMenu(const LanesOnScreen& lanes, const LaneHeaders& headers) {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const float right = frame_.places.tracesLeft - kNameDividerWidth * frame_.scale;
  if (headers.pinMenuOpened() || !ImGui::IsMouseClicked(ImGuiMouseButton_Right) || !ImGui::IsWindowHovered() ||
      !ImGui::IsMousePosValid() || mouse.x < frame_.places.namesLeft || mouse.x >= right ||
      (!headers.anyNameHovered() && ImGui::IsAnyItemHovered())) {
    return;
  }
  const auto found = std::ranges::find_if(lanes.shown, [&](const wv::PlacedLane& lane) {
    return mouse.y >= lane.visibleTop() && mouse.y < lane.visibleBottom();
  });
  if (found == lanes.shown.end()) return;
  const wv::PlacedLane& lane = *found;
  const bool ofChannel = lane.lane.key.kind == wv::LaneKind::Channel;
  waveform_.headerMenuLane = lane.lane.key;
  waveform_.headerMenuChannel = ofChannel ? frame_.deviceOf(lane.lane.source) : 0;
  waveform_.rowFormatTarget.reset();
  if (!ofChannel) {
    const gd::DecoderLaneModel& model = frame_.decoderLanes[lane.lane.source];
    const auto row = wv::decoderRowAtY(mouse.y, lane.top, frame_.sizes.decoderRow, model.rows.size());
    if (row && model.takesFormat[*row]) {
      waveform_.rowFormatTarget = std::pair{frame_.ui.decoders[lane.lane.source].id(), model.rows[*row].id};
    }
  }
  gui_popup::open("lane_header_menu", frame_.popupOwner);
}

}
