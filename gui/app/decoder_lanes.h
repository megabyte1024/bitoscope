/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <decoder.h>
#include <decoder_lane_model.h>
#include <decoder_lane_picture.h>
#include <lane_text_source.h>
#include <lanes_on_screen.h>

#include <cstddef>
#include <optional>

#include "lane_headers.h"
#include "waveform_frame.h"

namespace bitoscope::gui {

class GuiApp::DecoderLanes {
 public:
  DecoderLanes(const WaveformFrame& frame, const ShownTime& time, const TracesPointer& pointer, LaneHeaders& headers);

  void draw(const waveform_view::PlacedLane& lane, LaneLook look);

  bool rowMenuOpened() const { return rowMenuOpened_; }

 private:
  struct Drawn {
    const waveform_view::PlacedLane& lane;
    std::size_t decoder = 0;
    const gui_decode::DecoderLaneModel& model;
    const gui_decode::AnnotationTextSource& text;
    const waveform_view::LanePicture& picture;
  };

  void drawBackground(const waveform_view::PlacedLane& lane, LaneLook look) const;
  const waveform_view::LanePicture& pictureOf(std::size_t decoder, float laneTop,
                                              const gui_decode::AnnotationTextSource& text) const;
  void drawFindMarksOn(const Drawn& drawn) const;
  void answerPointer(const Drawn& drawn, LaneLook look);
  std::optional<decode::Annotation> itemUnderPointer(const Drawn& drawn, std::size_t slot) const;
  void openRowMenu(const Drawn& drawn, std::size_t slot, const std::optional<decode::Annotation>& item);
  void itemTooltip(const Drawn& drawn, std::size_t slot, const decode::Annotation& item) const;
  void notDrawnTooltip(const Drawn& drawn, std::size_t slot) const;
  double pointerColumn() const;

  const WaveformFrame& frame_;
  const ShownTime& time_;
  const TracesPointer& pointer_;
  LaneHeaders& headers_;
  bool rowMenuOpened_ = false;
};

}
