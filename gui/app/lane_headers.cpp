/*
 * SPDX-License-Identifier: MIT
 */

#include "lane_headers.h"

#include <annotation_shape.h>
#include <channel_names.h>
#include <decoder_lane_model.h>
#include <decoding_prefix.h>
#include <lane_buttons.h>
#include <lane_display.h>
#include <lane_header.h>
#include <lane_name_width.h>
#include <lane_pin_side.h>
#include <panel_decodes.h>
#include <popup.h>
#include <simple_trigger.h>
#include <trigger_selection.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

#include "color_popup.h"
#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace wv = waveform_view;
namespace gc = gui_capture;
namespace gd = gui_decode;

namespace {

static_assert(sizeof(gui_lane_header::NameEdit::text) == gc::kChannelNameMaxBytes + 1,
              "name field holds exactly longest kept channel name");

struct TriggerButtonSpec {
  Icon icon;
  trigger::MatchType type;
};

constexpr std::array<TriggerButtonSpec, 5> kTriggerButtons{{
  {Icon::TriggerRising, trigger::MatchType::kRising},
  {Icon::TriggerHigh, trigger::MatchType::kOne},
  {Icon::TriggerFalling, trigger::MatchType::kFalling},
  {Icon::TriggerLow, trigger::MatchType::kZero},
  {Icon::TriggerEdge, trigger::MatchType::kEdge},
}};

const char* triggerButtonTooltip(trigger::MatchType type) {
  switch (type) {
  case trigger::MatchType::kRising:
    return tr("Trigger on rising edge");
  case trigger::MatchType::kOne:
    return tr("Trigger while high");
  case trigger::MatchType::kFalling:
    return tr("Trigger on falling edge");
  case trigger::MatchType::kZero:
    return tr("Trigger while low");
  case trigger::MatchType::kEdge:
    return tr("Trigger on any edge");
  case trigger::MatchType::kNone:
    break;
  }
  return "";
}

const char* pinTooltip(wv::LanePlacement placement, wv::PinSide remembered) {
  switch (placement) {
  case wv::LanePlacement::Top:
    return tr("Pinned to top: click to unpin, right-click for more");
  case wv::LanePlacement::Bottom:
    return tr("Pinned to bottom: click to unpin, right-click for more");
  case wv::LanePlacement::Scroll:
    break;
  }
  return remembered == wv::PinSide::Top ? tr("Pin lane to top (right-click for more)")
                                        : tr("Pin lane to bottom (right-click for more)");
}

std::string laneWidgetId(const char* what, wv::LaneKey key) {
  return std::format("##{}_{}{}", what, key.kind == wv::LaneKind::Decoder ? 'd' : 'c', key.index);
}

wv::ColorChoice opaqueChoice(const ImVec4& color) {
  const wv::Rgb8 rgb = rgb8(color);
  return wv::ColorChoice::custom(0xFF000000u | std::uint32_t{rgb.r} << 16 | std::uint32_t{rgb.g} << 8 | rgb.b);
}

float widestChip(const std::vector<std::uint32_t>& devices, float em, float height) {
  float width = height;
  for (const std::uint32_t device : devices) {
    width = (std::max)(width, std::ceil(ImGui::CalcTextSize(std::to_string(device).c_str()).x + em * 0.5f));
  }
  return width;
}

std::string usedInSteps(const gui_trigger::StepNumbers& steps) {
  return trf("Used by trigger: {}", gui_trigger::stepsText(steps, currentTranslator()));
}

void drawSmallFlag(ImDrawList* draw, ImVec2 min, float height, ImU32 color) {
  const float pole = (std::max)(1.0f, std::round(height * 0.12f));
  const float top = min.y + std::round(height * 0.2f);
  const float left = min.x + std::round(height * 0.3f);
  const float cloth = std::round(height * 0.34f);
  draw->AddRectFilled(ImVec2(left, top), ImVec2(left + pole, min.y + std::round(height * 0.82f)), color);
  draw->AddTriangleFilled(ImVec2(left + pole, top), ImVec2(left + pole + std::round(height * 0.4f), top + cloth * 0.5f),
                          ImVec2(left + pole, top + cloth), color);
}

}

GuiApp::LaneHeaders::LaneHeaders(const WaveformFrame& frame, const LanesOnScreen& lanes)
    : frame_(frame),
      lanes_(lanes),
      triggerMatches_(gui_trigger::matchesOf(frame.ui.edited.trigger.row)),
      rememberedSide_(gui_prefs::effectiveLanePinSide(frame.ui.lanePinSide, frame.app.prefs_.lanePinSide)),
      pinSize_(frame.sizes.icon + frame.sizes.iconPadding.x * 2.0f, frame.sizes.icon + frame.sizes.iconPadding.y * 2.0f),
      pinLeft_((std::max)(frame.places.namesLeft,
                          frame.places.tracesLeft - ImGui::GetStyle().ItemSpacing.x - pinSize_.x)),
      nameRight_(pinLeft_ - ImGui::GetStyle().ItemSpacing.x * 0.5f),
      chipHeight_(std::round(frame.sizes.em * 1.15f)),
      chipRounding_(std::round(chipHeight_ * 0.3f)),
      chipWidth_(widestChip(frame.waveform.sources.laneDevice(), frame.sizes.em, chipHeight_)),
      nameGap_(std::round(frame.sizes.em * 0.25f)),
      namePad_(std::round(frame.sizes.em * 0.3f)),
      decoderSizes_(frame.decoderLanes.size()) {}

void GuiApp::LaneHeaders::drawChannels() {
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, frame_.sizes.iconPadding);
  for (const wv::PlacedLane& lane : lanes_.shown) {
    if (lane.lane.key.kind == wv::LaneKind::Channel) drawChannel(lane);
  }
  ImGui::PopStyleVar();
}

void GuiApp::LaneHeaders::drawChannel(const wv::PlacedLane& lane) {
  SessionWaveform& waveform = frame_.waveform;
  const LaneSizes& sizes = frame_.sizes;
  const std::uint32_t source = lane.lane.source;
  const LaneClip clip(ImVec2(frame_.places.namesLeft, lane.clipTop), ImVec2(frame_.places.tracesLeft, lane.clipBottom));
  const float blockTop = headerTop(lane.top);
  const ImVec2 chipMin = chipPlace(lane.top);
  const ImVec2 nameMin(chipMin.x + chipWidth_ + nameGap_, chipMin.y);
  if (dragByName(lane) &&
      gui_lane_header::nameClicked(waveform.laneDrag, nameMin, ImVec2(nameRight_, chipMin.y + chipHeight_))) {
    gui_lane_header::beginNameEdit(waveform.nameEdit, lane.lane.key, shownName(source));
  }
  drawChannelNumber(chipMin, source);
  ImGui::SetCursorScreenPos(chipMin);
  const std::string swatchId = std::format("##color_swatch_{}", source);
  if (pressed(lane, ImGui::InvisibleButton(swatchId.c_str(), ImVec2(chipWidth_, chipHeight_)))) {
    waveform.colorPickerChannel = frame_.deviceOf(source);
    loadColorDraft(waveform.colorDraft, frame_.colorOf(source));
    gui_popup::open("channel_color_picker", frame_.popupOwner);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", tr("Choose channel's color"));
  }
  const bool editingName = waveform.nameEdit.lane == lane.lane.key;
  if (!editingName) {
    drawChannelName(nameMin, source);
  }
  drawPinButton(lane, blockTop + (sizes.em - pinSize_.y) * 0.5f);
  drawTriggerButtons(lane, ImVec2(chipMin.x, blockTop + sizes.em + sizes.headerRowGap));
  if (editingName) {
    drawChannelNameField(lane, nameMin);
  }
}

void GuiApp::LaneHeaders::drawTriggerButtons(const wv::PlacedLane& lane, ImVec2 at) {
  GuiApp& app = frame_.app;
  SessionUi& ui = frame_.ui;
  const LaneSizes& sizes = frame_.sizes;
  const std::uint32_t device = frame_.deviceOf(lane.lane.source);
  if (const auto used = ui.triggerUse.stepsOfChannel.find(device); used != ui.triggerUse.stepsOfChannel.end()) {
    drawTriggerSteps(lane, at, used->second);
    return;
  }
  const bool usable = ui.settings && device < ui.settings->channels.size() && triggerMatches_.has_value();
  ImGui::BeginDisabled(!usable || runsOrRepeats(ui));
  for (const TriggerButtonSpec& button : kTriggerButtons) {
    ImGui::SetCursorScreenPos(at);
    trigger::MatchType set = trigger::MatchType::kNone;
    if (triggerMatches_) {
      for (const trigger::ChannelMatch& match : *triggerMatches_) {
        if (match.device_channel == device) set = match.type;
      }
    }
    const bool active = set == button.type;
    ImGui::PushStyleColor(ImGuiCol_Button, active ? ImGui::GetStyleColorVec4(ImGuiCol_Header)
                                                  : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    const std::string id = std::format("##trig{}_{}", lane.lane.source, static_cast<int>(button.type));
    const std::string tip =
      triggerMatches_ ? std::format("{}\n{}", triggerButtonTooltip(button.type),
                                    tr("On several channels: any edge, while all levels hold"))
                      : std::string(tr("Trigger with steps is set: change it in Trigger view"));
    if (pressed(lane, app.look_.iconButtonSized(id.c_str(), button.icon, sizes.iconPixels, tip.c_str())) && usable &&
        gui_trigger::setLaneButton(ui.edited.trigger, device, wv::toggleChannelTrigger(set, button.type),
                                   triggerLaneNames(ui))) {
      triggerMatches_ = gui_trigger::matchesOf(ui.edited.trigger.row);
      app.savePreferencesNow();
    }
    ImGui::PopStyleColor();
    at.x += sizes.icon + sizes.iconPadding.x * 2.0f + sizes.iconGap;
  }
  ImGui::EndDisabled();
}

void GuiApp::LaneHeaders::drawTriggerSteps(const wv::PlacedLane& lane, ImVec2 at, const gui_trigger::StepNumbers& steps) {
  const LaneSizes& sizes = frame_.sizes;
  const std::string id = laneWidgetId("trigger_steps", lane.lane.key);
  const ImGuiStyle& style = ImGui::GetStyle();
  const float textLeft = at.x + sizes.icon + sizes.iconPadding.x * 2.0f + style.ItemInnerSpacing.x;
  const float heightOfText = (std::max)(0.0f, sizes.em - sizes.icon);
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y - std::floor(heightOfText * 0.5f)));
  if (pressed(lane, frame_.app.look_.iconTextButton(
                      id.c_str(), Icon::Trigger, gui_trigger::stepsText(steps, currentTranslator()),
                      {.iconPixels = sizes.iconPixels,
                       .widestText = (std::max)(1.0f, frame_.places.tracesLeft - style.ItemSpacing.x - textLeft),
                       .selected = true}))) {
    frame_.app.showTriggerStep(frame_.ui, steps.front());
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    ImGui::SetTooltip("%s\n%s", usedInSteps(steps).c_str(), tr("Click to show Trigger view"));
  }
}

void GuiApp::LaneHeaders::drawChannelNameField(const wv::PlacedLane& lane, ImVec2 nameMin) {
  SessionUi& ui = frame_.ui;
  nameFieldDrawn_ = true;
  const std::string id = laneWidgetId("name_edit", lane.lane.key);
  const ImVec2 at = fieldPlace(nameMin);
  if (const auto typed = gui_lane_header::nameField(frame_.waveform.nameEdit, id.c_str(), at,
                                                    (std::max)(frame_.sizes.em, nameRight_ - at.x))) {
    if (gc::renameChannel(ui.channelUserNames, ui.channelNames, frame_.deviceOf(lane.lane.source), *typed)) {
      ui.capture.markViewEdited();
    }
  }
}

void GuiApp::LaneHeaders::drawPinButton(const wv::PlacedLane& lane, float y) {
  SessionUi& ui = frame_.ui;
  const bool pinned = lane.placement != wv::LanePlacement::Scroll;
  ImGui::SetCursorScreenPos(ImVec2(pinLeft_, y));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, frame_.sizes.iconPadding);
  if (!pinned) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  }
  const std::string id = laneWidgetId("pin", lane.lane.key);
  constexpr bool mirrored = false;
  if (pressed(lane, frame_.app.look_.iconButtonSized(id.c_str(), Icon::Pin, frame_.sizes.iconPixels,
                                               pinTooltip(lane.placement, rememberedSide_), mirrored, pinned))) {
    frame_.app.applyLaneAction(ui, wv::clickPin(ui.laneOrder, lane.lane.key, rememberedSide_));
  }
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    frame_.waveform.laneMenuKey = lane.lane.key;
    gui_popup::open("lane_pin_menu", frame_.popupOwner);
    pinMenuOpened_ = true;
  }
  if (!pinned) {
    ImGui::PopStyleColor();
  }
  ImGui::PopStyleVar();
}

bool GuiApp::LaneHeaders::dragByName(const wv::PlacedLane& lane) {
  const ImVec2 min(frame_.places.namesLeft, lane.top);
  const ImVec2 max(nameHandleRight(), lane.bottom());
  if (max.x - min.x < 1.0f || max.y - min.y < 1.0f) {
    return false;
  }
  const std::string id = laneWidgetId("name", lane.lane.key);
  if (gui_lane_header::dragHandle(frame_.waveform.laneDrag, lane.lane.key, id.c_str(), min, max, lane.top)) {
    anyNameHovered_ = true;
  }
  return true;
}

bool GuiApp::LaneHeaders::pressed(const wv::PlacedLane& lane, bool buttonPressed) {
  return gui_lane_header::headerControl(frame_.waveform.laneDrag, lane.lane.key, lane.top, buttonPressed);
}

bool GuiApp::LaneHeaders::nameHovered(wv::LaneKey key) const {
  return ImGui::GetHoveredID() == ImGui::GetID(laneWidgetId("name", key).c_str());
}

void GuiApp::LaneHeaders::takeDecoderClicks() {
  SessionWaveform& waveform = frame_.waveform;
  for (const wv::PlacedLane& lane : lanes_.shown) {
    if (lane.lane.key.kind != wv::LaneKind::Decoder) {
      continue;
    }
    const std::size_t d = lane.lane.source;
    const gd::DecoderConfig& config = frame_.ui.decoders[d];
    ImGui::PushID(laneWidgetId("rows", lane.lane.key).c_str());
    const wv::DecoderHeaderLayout header = wv::decoderHeaderLayout(decoderSizes(d));
    {
      const LaneClip clip(ImVec2(frame_.places.namesLeft, lane.clipTop), ImVec2(nameRight_, lane.clipBottom));
      const auto button = [&](const char* id, const wv::HeaderRect& rect) {
        ImGui::SetCursorScreenPos(placeInHeader(rect, lane.top));
        return pressed(lane, ImGui::InvisibleButton(id, ImVec2(static_cast<float>(rect.width),
                                                               static_cast<float>(rect.height))));
      };
      if (button("##decoder_color", header.square)) {
        waveform.colorPickerDecoder = config.id();
        loadColorDraft(waveform.colorDraft, config.color());
        gui_popup::open("decoder_color_picker", frame_.popupOwner);
      }
      if (ImGui::IsItemHovered()) {
        const gui_trigger::StepNumbers* const steps = stepsOfDecoder(d);
        ImGui::SetTooltip("%s", (steps == nullptr ? std::string(tr("Choose decoder color"))
                                                  : std::format("{}\n{}", tr("Choose decoder color"), usedInSteps(*steps)))
                                  .c_str());
      }
      if (waveform.nameEdit.lane != lane.lane.key) {
        if (button("##decoder_name", header.bar)) {
          gui_lane_header::beginNameEdit(waveform.nameEdit, lane.lane.key, frame_.ui.laneLabels.at(d).barName);
          waveform.decoderNameRefusal.reset();
        }
        if (ImGui::IsItemHovered() && frame_.ui.lanes.annotations.state(d) == gd::DecoderLaneState::Failed) {
          failureTooltip(d);
        }
      }
    }
    ImGui::PopID();
  }
}

void GuiApp::LaneHeaders::drawDecoder(const wv::PlacedLane& lane, LaneLook look) {
  const std::size_t d = lane.lane.source;
  if (look == LaneLook::InPlace) {
    dragByName(lane);
    drawPinButton(lane, lane.top + (frame_.sizes.decoderRow - pinSize_.y) * 0.5f);
  }
  drawDecoderName(lane, look);
  if (frame_.ui.lanes.annotations.state(d) == gd::DecoderLaneState::Failed) {
    drawFailureTip(lane, look);
  }
  drawRowNames(d, lane.top);
}

void GuiApp::LaneHeaders::drawDecoderName(const wv::PlacedLane& lane, LaneLook look) {
  SessionWaveform& waveform = frame_.waveform;
  const std::size_t d = lane.lane.source;
  const float left = frame_.places.namesLeft;
  const wv::DecoderHeaderLayout header = wv::decoderHeaderLayout(decoderSizes(d));
  const bool editingName = look == LaneLook::InPlace && waveform.nameEdit.lane == lane.lane.key;
  const ImVec2 nameMin = placeInHeader(header.bar, lane.top);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(left, lane.top), ImVec2(nameRight_, lane.top + frame_.sizes.decoderRow), true);
  const ImVec2 square = placeInHeader(header.square, lane.top);
  drawColorBox(square, static_cast<float>(header.square.width), 0.0f, colorOfDecoder(d), std::string());
  if (stepsOfDecoder(d) != nullptr) {
    drawSmallFlag(draw, square, chipHeight_, color32(wv::selectorButtonColors(colorOfDecoder(d), frame_.dark).selectedText));
  }
  if (!editingName) {
    const bool failed = frame_.ui.lanes.annotations.state(d) == gd::DecoderLaneState::Failed;
    drawColorBox(nameMin, static_cast<float>(header.bar.width), namePad_,
                 failed ? opaqueChoice(errorTextColor(frame_.dark)) : colorOfDecoder(d), frame_.ui.laneLabels.at(d).barName);
  }
  draw->PopClipRect();
  const ImVec2 fieldAt = fieldPlace(nameMin);
  if (const std::optional<wv::HeaderSpan> span =
        editingName ? wv::decoderNameFieldSpan(header, static_cast<double>(fieldAt.x - left),
                                               static_cast<double>(nameRight_ - left))
                    : std::nullopt) {
    nameFieldDrawn_ = true;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, frame_.sizes.iconPadding);
    const std::string id = laneWidgetId("name_edit", lane.lane.key);
    if (auto typed = gui_lane_header::nameField(waveform.nameEdit, id.c_str(), fieldAt,
                                                static_cast<float>(span->right - span->left))) {
      typedDecoderName_ = TypedDecoderName{d, std::move(*typed)};
    }
    ImGui::PopStyleVar();
  }
  if (look == LaneLook::InPlace && waveform.decoderNameRefusal &&
      waveform.decoderNameRefusal->decoderId == frame_.ui.decoders[d].id()) {
    drawNameRefusal(nameMin);
  }
}

void GuiApp::LaneHeaders::drawNameRefusal(ImVec2 nameMin) const {
  ImGui::SetNextWindowPos(ImVec2(nameMin.x, nameMin.y + chipHeight_ + ImGui::GetStyle().ItemInnerSpacing.y));
  const std::string window = std::format("##decoder_name_refusal_{}", frame_.sessionId);
  ImGui::Begin(window.c_str(), nullptr,
               ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoDecoration |
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking);
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(frame_.dark));
  ImGui::PushTextWrapPos(frame_.sizes.em * kTooltipWrapEm);
  ImGui::TextUnformatted(frame_.waveform.decoderNameRefusal->message.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::End();
}

void GuiApp::LaneHeaders::drawFailureTip(const wv::PlacedLane& lane, LaneLook look) const {
  const ImVec2 headerMin(frame_.places.namesLeft, lane.top);
  const ImVec2 headerMax(nameHandleRight(), lane.top + frame_.sizes.decoderRow);
  const bool overFreeHeader =
    look == LaneLook::Dragged ? !ImGui::IsAnyItemHovered() : nameHovered(lane.lane.key);
  if (overFreeHeader && ImGui::GetActiveID() == 0 &&
      !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
      ImGui::IsMouseHoveringRect(headerMin, headerMax)) {
    failureTooltip(lane.lane.source);
  }
}

void GuiApp::LaneHeaders::drawRowNames(std::size_t d, float laneTop) {
  const float left = frame_.places.namesLeft;
  const float rowHeight = frame_.sizes.decoderRow;
  const wv::DecoderHeaderSizes& sizes = decoderSizes(d);
  const wv::DecoderRowPlace place = wv::decoderRowPlace(sizes, wv::decoderHeaderLayout(sizes));
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (std::size_t slot = 0; slot < frame_.decoderLanes[d].rows.size(); ++slot) {
    const RowLine line = rowLine(d, slot);
    const float rowTop = laneTop + static_cast<float>(slot) * rowHeight;
    draw->PushClipRect(ImVec2(left, rowTop), ImVec2(nameRight_, rowTop + rowHeight), true);
    draw->AddText(ImVec2(left + static_cast<float>(place.textX), rowTop + (rowHeight - frame_.sizes.em) * 0.5f),
                  line.color, line.text.c_str());
    draw->PopClipRect();
  }
}

void GuiApp::LaneHeaders::failureTooltip(std::size_t d) const {
  wrappedTooltip(frame_.ui.lanes.annotations.error(d), frame_.sizes.em);
}

void GuiApp::LaneHeaders::drawDraggedChannel(std::uint32_t lane, float laneTop) {
  const ImVec2 chipMin = chipPlace(laneTop);
  drawChannelNumber(chipMin, lane);
  drawChannelName(ImVec2(chipMin.x + chipWidth_ + nameGap_, chipMin.y), lane);
}

float GuiApp::LaneHeaders::headerTop(float laneTop) const {
  return laneTop + (frame_.sizes.channelLane - frame_.sizes.header) * 0.5f;
}

ImVec2 GuiApp::LaneHeaders::chipPlace(float laneTop) const {
  return ImVec2(frame_.places.namesLeft + ImGui::GetStyle().ItemSpacing.x,
                headerTop(laneTop) + (frame_.sizes.em - chipHeight_) * 0.5f);
}

ImVec2 GuiApp::LaneHeaders::fieldPlace(ImVec2 nameMin) const {
  const ImVec2 padding = frame_.sizes.iconPadding;
  return ImVec2(nameMin.x + namePad_ - padding.x,
                gui_lane_header::capCentredTextY(nameMin.y, chipHeight_) - padding.y);
}

ImVec2 GuiApp::LaneHeaders::placeInHeader(const wv::HeaderRect& rect, float laneTop) const {
  return ImVec2(frame_.places.namesLeft + static_cast<float>(rect.x), laneTop + static_cast<float>(rect.y));
}

float GuiApp::LaneHeaders::nameHandleRight() const {
  return (std::max)(frame_.places.namesLeft + 1.0f, frame_.places.tracesLeft - kNameDividerWidth * frame_.scale);
}

void GuiApp::LaneHeaders::drawColorBox(ImVec2 min, float width, float textX, const wv::ColorChoice& choice,
                                       const std::string& text) const {
  const wv::SelectorButtonColors colors = wv::selectorButtonColors(choice, frame_.dark);
  const ImVec2 max(min.x + width, min.y + chipHeight_);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddRectFilled(min, max, color32(colors.fill), chipRounding_);
  if (colors.outlined) {
    addEdgeCentredOutline(draw, min, max, color32(colors.outline), chipRounding_,
                          (std::max)(1.0f, std::round(frame_.scale)));
  }
  draw->PushClipRect(min, ImVec2(max.x - chipRounding_ * 0.5f, max.y), true);
  draw->AddText(ImVec2(min.x + textX, gui_lane_header::capCentredTextY(min.y, chipHeight_)),
                color32(colors.selectedText), text.c_str());
  draw->PopClipRect();
}

void GuiApp::LaneHeaders::drawChannelNumber(ImVec2 min, std::uint32_t lane) const {
  const std::string number = std::to_string(frame_.deviceOf(lane));
  drawColorBox(min, chipWidth_, gui_lane_header::inkCentredTextX(number, 0.0f, chipWidth_), frame_.colorOf(lane), number);
}

void GuiApp::LaneHeaders::drawChannelName(ImVec2 min, std::uint32_t lane) const {
  const float width = nameRight_ - min.x;
  if (width <= namePad_ * 2.0f) {
    return;
  }
  drawColorBox(min, width, namePad_, frame_.colorOf(lane), shownName(lane));
}

std::string GuiApp::LaneHeaders::shownName(std::uint32_t lane) const {
  return gc::shownChannelName(frame_.ui.channelUserNames, frame_.ui.channelNames, frame_.deviceOf(lane));
}

GuiApp::LaneHeaders::RowLine GuiApp::LaneHeaders::rowLine(std::size_t d, std::size_t slot) const {
  SessionUi& ui = frame_.ui;
  const std::vector<decode::AnnotationRow>& rows = frame_.decoderLanes[d].rows;
  RowLine line{wv::decoderRowHeader(ui.laneLabels.at(d).laneLabel, rows[slot].name, rows.size()), frame_.colors.text};
  if (slot != 0) return line;
  const gd::DecoderLaneState state = ui.lanes.annotations.state(d);
  const gd::LaneProgress* progress = ui.lanes.annotations.progress(d);
  const wv::LaneStatus status = wv::decoderLaneStatus(
    state == gd::DecoderLaneState::Decoding, state == gd::DecoderLaneState::Failed,
    ui.lanes.annotations.drawn(d) != nullptr,
    progress != nullptr ? std::optional<int>(progress->percent) : std::nullopt,
    ui.lanes.decodes.laneCaptureMode(shownRun(ui).has_value(), shownRun(ui) && gd::liveDecodingAllowed(*shownRun(ui)),
                                     ui.lanes.annotations.runPositionOf(d)));
  switch (status.kind) {
    case wv::LaneStatusKind::Decoding:
      line.text = std::format("{} - {}", line.text, tr("decoding..."));
      line.color = frame_.colors.muted;
      break;
    case wv::LaneStatusKind::DecodingPercent:
      line.text = std::format("{} - {}", line.text, trf("decoding {}%", status.percent));
      line.color = frame_.colors.muted;
      break;
    case wv::LaneStatusKind::StartsWhenCaptureEnds:
      line.text = std::format("{} - {}", line.text, tr("decoding starts when capture ends"));
      line.color = frame_.colors.muted;
      break;
    case wv::LaneStatusKind::Failed:
      line.text = std::format("{}: {}", line.text, ui.lanes.annotations.error(d));
      line.color = ImGui::GetColorU32(errorTextColor(frame_.dark));
      break;
    case wv::LaneStatusKind::None:
      break;
  }
  return line;
}

wv::ColorChoice GuiApp::LaneHeaders::colorOfDecoder(std::size_t d) const {
  return frame_.ui.decoders[d].color().value_or(opaqueChoice(ImGui::ColorConvertU32ToFloat4(frame_.colors.accent)));
}

const gui_trigger::StepNumbers* GuiApp::LaneHeaders::stepsOfDecoder(std::size_t d) const {
  const auto& used = frame_.ui.triggerUse.stepsOfDecoder;
  const auto steps = used.find(frame_.ui.decoders[d].id());
  return steps == used.end() ? nullptr : &steps->second;
}

wv::DecoderHeaderSizes GuiApp::LaneHeaders::measureDecoder(std::size_t d, double columnRight) const {
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  wv::DecoderHeaderSizes sizes;
  sizes.rowHeight = frame_.sizes.decoderRow;
  sizes.em = frame_.sizes.em;
  sizes.indent = spacing;
  sizes.box = chipHeight_;
  sizes.boxGap = nameGap_;
  sizes.nameText = ImGui::CalcTextSize(frame_.ui.laneLabels.at(d).barName.c_str()).x;
  sizes.namePadding = namePad_;
  sizes.zoneGap = spacing;
  sizes.columnRight = columnRight;
  for (const double width : rowTextWidths(d)) {
    sizes.widestRowText = (std::max)(sizes.widestRowText, width);
  }
  return sizes;
}

std::vector<double> GuiApp::LaneHeaders::rowTextWidths(std::size_t d) const {
  std::vector<double> widths;
  for (std::size_t slot = 0; slot < frame_.decoderLanes[d].rows.size(); ++slot) {
    widths.push_back(ImGui::CalcTextSize(rowLine(d, slot).text.c_str()).x);
  }
  return widths;
}

const wv::DecoderHeaderSizes& GuiApp::LaneHeaders::decoderSizes(std::size_t d) {
  if (!decoderSizes_[d]) {
    decoderSizes_[d] = measureDecoder(d, static_cast<double>(nameRight_ - frame_.places.namesLeft));
  }
  return *decoderSizes_[d];
}

wv::HeaderParts GuiApp::LaneHeaders::partsOfChannel(std::uint32_t lane) const {
  const double spacing = ImGui::GetStyle().ItemSpacing.x;
  wv::HeaderParts parts;
  parts.indent = spacing;
  parts.marker = chipWidth_;
  parts.markerGap = nameGap_;
  parts.text = ImGui::CalcTextSize(shownName(lane).c_str()).x + 2.0f * namePad_;
  parts.pin = pinSize_.x;
  parts.pinGap = spacing * 0.5;
  parts.trailing = spacing;
  return parts;
}

std::vector<wv::HeaderParts> GuiApp::LaneHeaders::partsOfDecoder(std::size_t d) const {
  constexpr double kNoLimit = 1.0e9;
  const double spacing = ImGui::GetStyle().ItemSpacing.x;
  const wv::DecoderHeaderSizes whole = measureDecoder(d, kNoLimit);
  wv::DecoderHeaderMetrics metrics;
  metrics.indent = spacing;
  metrics.leftZone = wv::decoderHeaderLayout(whole).leftZone + whole.zoneGap;
  metrics.textGap = nameGap_;
  metrics.pin = pinSize_.x;
  metrics.pinGap = spacing * 0.5;
  metrics.trailing = spacing;
  return wv::decoderLaneHeaders(rowTextWidths(d), metrics);
}

float GuiApp::LaneHeaders::fittedWidth() const {
  std::vector<wv::HeaderParts> headers;
  for (const wv::PlacedLane& lane : lanes_.shown) {
    if (lane.lane.key.kind == wv::LaneKind::Channel) {
      headers.push_back(partsOfChannel(lane.lane.source));
    } else {
      const std::vector<wv::HeaderParts> rows = partsOfDecoder(lane.lane.source);
      headers.insert(headers.end(), rows.begin(), rows.end());
    }
  }
  const float least = gui_prefs::laneNameWidthPixels(gui_prefs::kLaneNameWidthMinCentiEm, frame_.sizes.em, 0.0f);
  return static_cast<float>(std::ceil(wv::fitHeaderWidth(headers, 1.0, least, frame_.places.namesWidest)));
}

}
