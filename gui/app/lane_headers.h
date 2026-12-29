/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <channel_match.h>
#include <color_choice.h>
#include <decoder_header.h>
#include <header_fit.h>
#include <lane_order.h>
#include <lanes_on_screen.h>
#include <trigger_use.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "waveform_frame.h"

namespace bitoscope::gui {

struct TypedDecoderName {
  std::size_t decoder = 0;
  std::string text;
};

class GuiApp::LaneHeaders {
 public:
  LaneHeaders(const WaveformFrame& frame, const LanesOnScreen& lanes);

  void drawChannels();
  void takeDecoderClicks();
  void drawDecoder(const waveform_view::PlacedLane& lane, LaneLook look);
  void drawDraggedChannel(std::uint32_t lane, float laneTop);

  float fittedWidth() const;
  bool nameHovered(waveform_view::LaneKey key) const;
  bool anyNameHovered() const { return anyNameHovered_; }
  bool pinMenuOpened() const { return pinMenuOpened_; }
  bool nameFieldDrawn() const { return nameFieldDrawn_; }
  const std::optional<TypedDecoderName>& typedDecoderName() const { return typedDecoderName_; }

 private:
  struct RowLine {
    std::string text;
    ImU32 color = 0;
  };

  void drawChannel(const waveform_view::PlacedLane& lane);
  void drawTriggerButtons(const waveform_view::PlacedLane& lane, ImVec2 at);
  void drawTriggerSteps(const waveform_view::PlacedLane& lane, ImVec2 at, const gui_trigger::StepNumbers& steps);
  void drawChannelNameField(const waveform_view::PlacedLane& lane, ImVec2 nameMin);
  void drawPinButton(const waveform_view::PlacedLane& lane, float y);
  bool dragByName(const waveform_view::PlacedLane& lane);
  bool pressed(const waveform_view::PlacedLane& lane, bool buttonPressed);

  void drawDecoderName(const waveform_view::PlacedLane& lane, LaneLook look);
  void drawNameRefusal(ImVec2 nameMin) const;
  void drawFailureTip(const waveform_view::PlacedLane& lane, LaneLook look) const;
  void drawRowNames(std::size_t decoder, float laneTop);
  void failureTooltip(std::size_t decoder) const;

  float headerTop(float laneTop) const;
  ImVec2 chipPlace(float laneTop) const;
  ImVec2 fieldPlace(ImVec2 nameMin) const;
  ImVec2 placeInHeader(const waveform_view::HeaderRect& rect, float laneTop) const;
  float nameHandleRight() const;
  void drawColorBox(ImVec2 min, float width, float textX, const waveform_view::ColorChoice& choice,
                    const std::string& text) const;
  void drawChannelNumber(ImVec2 min, std::uint32_t lane) const;
  void drawChannelName(ImVec2 min, std::uint32_t lane) const;
  std::string shownName(std::uint32_t lane) const;

  RowLine rowLine(std::size_t decoder, std::size_t slot) const;
  waveform_view::ColorChoice colorOfDecoder(std::size_t decoder) const;
  const gui_trigger::StepNumbers* stepsOfDecoder(std::size_t decoder) const;
  std::vector<double> rowTextWidths(std::size_t decoder) const;
  waveform_view::DecoderHeaderSizes measureDecoder(std::size_t decoder, double columnRight) const;
  const waveform_view::DecoderHeaderSizes& decoderSizes(std::size_t decoder);

  waveform_view::HeaderParts partsOfChannel(std::uint32_t lane) const;
  std::vector<waveform_view::HeaderParts> partsOfDecoder(std::size_t decoder) const;

  const WaveformFrame& frame_;
  const LanesOnScreen& lanes_;
  std::optional<std::vector<trigger::ChannelMatch>> triggerMatches_;
  const waveform_view::PinSide rememberedSide_;
  const ImVec2 pinSize_;
  const float pinLeft_;
  const float nameRight_;
  const float chipHeight_;
  const float chipRounding_;
  const float chipWidth_;
  const float nameGap_;
  const float namePad_;
  std::vector<std::optional<waveform_view::DecoderHeaderSizes>> decoderSizes_;

  bool nameFieldDrawn_ = false;
  bool anyNameHovered_ = false;
  bool pinMenuOpened_ = false;
  std::optional<TypedDecoderName> typedDecoderName_;
};

}
