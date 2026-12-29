/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <capture_session.h>
#include <capture_trim.h>
#include <capture_waveform_source.h>
#include <color_choice.h>
#include <column_cache.h>
#include <cursors.h>
#include <extent_waveform_source.h>
#include <lane_header.h>
#include <lane_glide.h>
#include <lane_order.h>
#include <live_tail_source.h>
#include <live_view.h>
#include <marker_list.h>
#include <pointer_grab.h>
#include <pass_uploads.h>
#include <source_chain.h>
#include <row_spec.h>
#include <trigger_request.h>
#include <viewport.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "find_box.h"

namespace bitoscope::gui {

struct SessionWaveform {
  std::uint64_t view = 0;

  gui_waveform_frame::WaveformSourceChain sources;
  std::optional<std::vector<std::uint32_t>> channelsWithPulses;
  std::string note;
  bool noteIsProblem = false;

  std::optional<waveform_view::Viewport> viewport;
  bool fitted = false;
  bool viewOfCapture = false;
  std::uint64_t fittedRequestedSamples = 0;
  std::optional<waveform_view::CarriedView> carriedView;
  waveform_view::LiveEdge liveEdge;
  bool showCursors = false;
  std::optional<waveform_view::CursorPair> cursors;
  waveform_view::PointerGrab grab;
  double grabbedSample = 0;
  double panScrollAtPress = 0;
  double panPressY = 0;
  waveform_view::LaneGlide laneGlide;

  waveform_view::MarkerList markers;
  std::optional<waveform_view::MarkerId> contextMarker;
  std::optional<waveform_view::MarkerId> renamingMarker;
  std::array<char, 64> renameBuffer{};
  bool renameFocusPending = false;

  std::optional<waveform_view::MarkerId> selectedMarker;
  bool rulerPressDragged = false;
  bool tracesPressDragged = false;
  int tracesPressClicks = 0;
  bool tracesPressOnLine = false;
  bool tracesPreviousPressDragged = false;

  std::optional<std::uint32_t> colorPickerChannel;
  std::array<float, 4> colorDraft{};
  std::optional<std::string> colorPickerDecoder;
  struct DecoderNameRefusal {
    std::string decoderId;
    std::string message;
    int frame = 0;
  };
  std::optional<DecoderNameRefusal> decoderNameRefusal;
  std::optional<std::pair<std::string, std::uint32_t>> rowFormatTarget;
  std::optional<std::uint64_t> trimPoint;
  struct ItemTake {
    std::expected<trigger_row::RowSpec, std::string> row;
    std::string sentence;
  };
  std::optional<ItemTake> itemTake;
  bool menuOpenedByKey = false;
  double menuOpenedAt = 0.0;
  std::optional<gui_capture::TrimSide> trimHovered;

  gui_lane_header::DragState laneDrag;
  std::optional<waveform_view::LaneKey> laneMenuKey;
  std::optional<waveform_view::LaneKey> headerMenuLane;
  std::uint32_t headerMenuChannel = 0;
  gui_lane_header::NameEdit nameEdit;

  FindBox find;
  std::optional<std::uint64_t> matchReveal;

  gui_waveform_frame::ColumnCache columns;
  waveform_view::PassUploads passUploads;
};

}
