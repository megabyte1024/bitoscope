/*
 * SPDX-License-Identifier: MIT
 */

#include "decoder_lanes.h"

#include <annotation_colors.h>
#include <annotation_groups.h>
#include <annotation_shape.h>
#include <annotation_store.h>
#include <byte_values.h>
#include <decoding_prefix.h>
#include <derived_lane_rows.h>
#include <frame_probe.h>
#include <interaction.h>
#include <lane_derivation.h>
#include <lane_layout.h>
#include <lane_picture_cache.h>
#include <popup.h>
#include <word_list_text.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "find_box.h"
#include "tr.h"

namespace bitoscope::gui {

namespace ag = annotation_groups;
namespace wv = waveform_view;
namespace gd = gui_decode;

namespace {

constexpr std::size_t kTooltipWordListChars = 1024;

const char* byteValueLabel(gd::ByteValueKind kind) {
  switch (kind) {
  case gd::ByteValueKind::U16Le:
    return tr("16-bit LE");
  case gd::ByteValueKind::U16Be:
    return tr("16-bit BE");
  case gd::ByteValueKind::U32Le:
    return tr("32-bit LE");
  case gd::ByteValueKind::U32Be:
    return tr("32-bit BE");
  case gd::ByteValueKind::F32Le:
    return tr("Float LE");
  case gd::ByteValueKind::F32Be:
    break;
  }
  return tr("Float BE");
}

void drawByteValueLines(const std::vector<gd::ByteValueLine>& lines, float em) {
  const float gap = em;
  float labelWidth = 0.0f;
  float valueWidth = 0.0f;
  for (const gd::ByteValueLine& line : lines) {
    labelWidth = (std::max)(labelWidth, ImGui::CalcTextSize(byteValueLabel(line.kind)).x);
    valueWidth = (std::max)(valueWidth, ImGui::CalcTextSize(line.text.c_str()).x);
  }
  ImGui::Separator();
  for (const gd::ByteValueLine& line : lines) {
    ImGui::TextUnformatted(byteValueLabel(line.kind));
    ImGui::SameLine(labelWidth + gap + valueWidth - ImGui::CalcTextSize(line.text.c_str()).x);
    ImGui::TextUnformatted(line.text.c_str());
  }
}

ImVec2 imVec(wv::LanePoint p) { return ImVec2(p.x, p.y); }

void emitLanePicture(ImDrawList* draw, const wv::LanePicture& picture) {
  for (const wv::LanePrimitive& p : picture.primitives) {
    switch (p.kind) {
    case wv::LanePrimitiveKind::Rect:
      draw->AddRectFilled(imVec(p.points[0]), imVec(p.points[1]), p.color);
      break;
    case wv::LanePrimitiveKind::Polygon: {
      std::array<ImVec2, 6> points;
      for (std::size_t i = 0; i < p.pointCount; ++i) points[i] = imVec(p.points[i]);
      draw->AddConvexPolyFilled(points.data(), p.pointCount, p.color);
      draw->AddPolyline(points.data(), p.pointCount, p.outline, picture.lineWidth, ImDrawFlags_Closed);
      break;
    }
    case wv::LanePrimitiveKind::Text: {
      const std::string_view text = picture.textOf(p);
      draw->AddText(imVec(p.points[0]), p.color, text.data(), text.data() + text.size());
      break;
    }
    case wv::LanePrimitiveKind::Line:
      draw->AddLine(imVec(p.points[0]), imVec(p.points[1]), p.color, picture.lineWidth);
      break;
    case wv::LanePrimitiveKind::PushClip:
      draw->PushClipRect(imVec(p.points[0]), imVec(p.points[1]), true);
      break;
    case wv::LanePrimitiveKind::PopClip:
      draw->PopClipRect();
      break;
    }
  }
}

std::uint32_t packColor(wv::Rgb8 color) { return color32(color); }

const ag::AnnotationGroups& groupsOf(const gd::ShownResult& result) {
  static const ag::AnnotationGroups kNone;
  const gd::DecodedAnnotations* decoded = result.annotations.get();
  return decoded != nullptr ? decoded->groups() : kNone;
}

bool isOver(const wv::PlacedLane& lane, float y) { return y >= lane.visibleTop() && y < lane.visibleBottom(); }

}

GuiApp::DecoderLanes::DecoderLanes(const WaveformFrame& frame, const ShownTime& time, const TracesPointer& pointer,
                                   LaneHeaders& headers)
    : frame_(frame), time_(time), pointer_(pointer), headers_(headers) {}

void GuiApp::DecoderLanes::draw(const wv::PlacedLane& lane, LaneLook look) {
  BITOSCOPE_DRAW_PART(lanePart, frame_.app.frameProbe_, DecoderLanes);
  const WaveformPlaces& places = frame_.places;
  const LaneClip laneClip(ImVec2(places.namesLeft, lane.clipTop), ImVec2(places.tracesRight, lane.clipBottom));
  drawBackground(lane, look);
  headers_.drawDecoder(lane, look);

  const std::size_t d = lane.lane.source;
  const gd::DecoderLaneModel& model = frame_.decoderLanes[d];
  if (model.shown == nullptr) return;
  const gd::AnnotationTextSource text(model.shown, frame_.ui.decoders[d], frame_.app.prefs_.hexStyle,
                                      frame_.ui.laneLabels.at(d).rowSources, [](std::string_view s) {
                                        return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x;
                                      });
  const Drawn drawn{lane, d, model, text, pictureOf(d, lane.top, text)};
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(ImVec2(places.tracesLeft, lane.visibleTop()), ImVec2(places.tracesRight, lane.visibleBottom()), true);
  emitLanePicture(draw, drawn.picture);
  draw->PopClipRect();
  if (look == LaneLook::InPlace) drawFindMarksOn(drawn);
  answerPointer(drawn, look);
}

void GuiApp::DecoderLanes::drawBackground(const wv::PlacedLane& lane, LaneLook look) const {
  const WaveformPlaces& places = frame_.places;
  const PixelGrid& pixels = frame_.pixels;
  const std::size_t d = lane.lane.source;
  const std::size_t rowCount = frame_.decoderLanes[d].rows.size();
  const std::optional<wv::ColorChoice>& color = frame_.ui.decoders[d].color();
  const auto rowTop = [&](std::size_t slot) { return lane.top + static_cast<float>(slot) * frame_.sizes.decoderRow; };
  ImDrawList* draw = ImGui::GetWindowDrawList();
  for (std::size_t slot = 0; slot < rowCount; ++slot) {
    const ImVec2 rowEnd(places.tracesRight, rowTop(slot) + frame_.sizes.decoderRow);
    pixels.fill(draw, ImVec2(places.namesLeft, rowTop(slot)), rowEnd,
                withAlpha(frame_.colors.muted, frame_.dark ? 0.06f : 0.05f));
    if (color) {
      pixels.fill(draw, ImVec2(places.tracesLeft, rowTop(slot)), rowEnd,
                  color32(wv::laneBackgroundFor(*color, frame_.dark)));
    }
  }
  if (look == LaneLook::InPlace) {
    const float top = lane.visibleTop();
    const float bottom = lane.visibleBottom();
    draw->PushClipRect(ImVec2(places.tracesLeft, top), ImVec2(places.tracesRight, bottom), true);
    time_.drawGrid(draw, frame_.colors.grid, top, bottom);
    draw->PopClipRect();
  }
  for (std::size_t slot = 1; slot < rowCount; ++slot) {
    draw->AddLine(pixelCentre(places.namesLeft, rowTop(slot)), pixelCentre(places.tracesRight, rowTop(slot)),
                  withAlpha(frame_.colors.muted, 0.3f), pixels.lineWidth());
  }
}

const wv::LanePicture& GuiApp::DecoderLanes::pictureOf(std::size_t d, float laneTop,
                                                       const gd::AnnotationTextSource& text) const {
  SessionUi& ui = frame_.ui;
  const gd::DecoderLaneModel& model = frame_.decoderLanes[d];
  const gd::LaneProgress* progress = ui.lanes.annotations.progress(d);
  gd::LanePictureSources sources;
  sources.lane = &model;
  sources.config = &ui.decoders[d];
  sources.labels = &ui.laneLabels.at(d);
  sources.hexStyle = frame_.app.prefs_.hexStyle;
  sources.captureSerial = ui.laneViewSerial;
  sources.fontSerial = frame_.app.look_.fontSerial();
  sources.watermark = progress != nullptr ? progress->watermark : 0;
  sources.columns = time_.axis.columns();
  sources.columnCount = frame_.places.columnCount;
  sources.geometry.traceLeft = frame_.places.tracesLeft;
  sources.geometry.traceRight = frame_.places.tracesRight;
  for (std::size_t slot = 0; slot < model.rows.size(); ++slot) {
    sources.geometry.rowTops.push_back(laneTop + static_cast<float>(slot) * frame_.sizes.decoderRow);
  }
  sources.style.em = frame_.sizes.em;
  sources.style.decoderPitch = frame_.sizes.decoderRow;
  sources.style.lineWidth = frame_.pixels.lineWidth();
  sources.style.framebufferScale = frame_.pixels.framebufferScale();
  sources.style.dark = frame_.dark;
  sources.style.neutralFill = rgb8(ImGui::ColorConvertU32ToFloat4(frame_.colors.accent));
  sources.style.ink = color32(wv::annotationTextColor(frame_.dark));
  sources.style.hatchFill = withAlpha(frame_.colors.muted, frame_.dark ? kHatchAlphaOnDark : kHatchAlphaOnLight);
  sources.style.hatchStripe = withAlpha(frame_.colors.muted, frame_.dark ? 0.45f : 0.35f);
  sources.pack = &packColor;
  sources.text = &text;
  if (ui.lanePictures.size() != ui.decoders.size()) ui.lanePictures.resize(ui.decoders.size());
  return ui.lanePictures[d].picture(sources);
}

void GuiApp::DecoderLanes::drawFindMarksOn(const Drawn& drawn) const {
  const wv::Viewport& columns = time_.axis.columns();
  FindMarkLane marks;
  marks.decoder = static_cast<std::uint32_t>(drawn.decoder);
  marks.rows = drawn.model.rows;
  marks.top = drawn.lane.top;
  marks.rowPitch = frame_.sizes.decoderRow;
  marks.clipMin = ImVec2(frame_.places.tracesLeft, drawn.lane.visibleTop());
  marks.clipMax = ImVec2(frame_.places.tracesRight, drawn.lane.visibleBottom());
  marks.firstSample = static_cast<std::uint64_t>((std::max)(0.0, std::floor(columns.firstVisibleSample())));
  marks.endSample = static_cast<std::uint64_t>(
    (std::max)(0.0, std::ceil(columns.pixelToSample(static_cast<double>(frame_.places.columnCount))) + 1.0));
  marks.samplesPerPixel = columns.samplesPerPixel() * static_cast<double>(frame_.pixels.framebufferScale());
  marks.sampleX = [this](std::uint64_t sample) { return time_.axis.x(sample); };
  marks.color = frame_.colors.selection;
  marks.frameWidth = frame_.selectionLineWidth();
  marks.minWidth = 2.0f * frame_.pixels.lineWidth();
  drawFindMarks(ImGui::GetWindowDrawList(), frame_.waveform.find, marks);
}

double GuiApp::DecoderLanes::pointerColumn() const {
  const float framebufferScale = frame_.pixels.framebufferScale();
  return static_cast<double>(ImGui::GetIO().MousePos.x) * framebufferScale -
         std::round(frame_.places.tracesLeft * framebufferScale);
}

void GuiApp::DecoderLanes::answerPointer(const Drawn& drawn, LaneLook look) {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  const std::optional<std::size_t> slot =
    wv::decoderRowAtY(mouse.y, drawn.lane.top, frame_.sizes.decoderRow, drawn.model.rows.size());
  if (!slot) return;
  const double column = pointerColumn();
  const bool overTraces = pointer_.resting && isOver(drawn.lane, mouse.y);
  const bool overItem = overTraces && column >= 0.0 && column < static_cast<double>(frame_.places.columnCount) &&
                        wv::laneColumnHittable(drawn.picture.hatched, column);
  const std::optional<decode::Annotation> item =
    overItem ? itemUnderPointer(drawn, *slot) : std::optional<decode::Annotation>();
  if (look == LaneLook::InPlace && overTraces && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    openRowMenu(drawn, *slot, item);
  }
  if (item) {
    itemTooltip(drawn, *slot, *item);
  }
  if (look == LaneLook::InPlace && ImGui::GetActiveID() == 0 &&
      !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
      headers_.nameHovered(drawn.lane.lane.key) && mouse.x < frame_.places.tracesLeft) {
    notDrawnTooltip(drawn, *slot);
  }
}

std::optional<decode::Annotation> GuiApp::DecoderLanes::itemUnderPointer(const Drawn& drawn, std::size_t slot) const {
  const double column = pointerColumn();
  const wv::Viewport& columns = time_.axis.columns();
  annotation_groups::AnnotationReader reader(groupsOf(*drawn.model.shown));
  if (const auto error = wv::errorLineAt(reader, drawn.model.rows[slot].id, drawn.model.visibility,
                                         drawn.picture.errorLines, columns, frame_.places.columnCount,
                                         static_cast<std::uint32_t>(column))) {
    return reader.at(*error);
  }
  if (drawn.picture.summarized) {
    return wv::laneRowAnnotationAt(groupsOf(*drawn.model.shown), drawn.model.derivation.rows, drawn.model.rows[slot].id,
                                   drawn.model.visibility, columns.firstVisibleSample(), columns.samplesPerPixel(),
                                   frame_.places.columnCount, static_cast<std::uint32_t>(column));
  }
  const wv::RowLayout& layout = drawn.picture.rowLayouts[slot];
  const auto at = wv::rowMarkAtColumn(layout.marks, column);
  if (!at) return std::nullopt;
  return layout.annotations[*at];
}

void GuiApp::DecoderLanes::openRowMenu(const Drawn& drawn, std::size_t slot,
                                       const std::optional<decode::Annotation>& item) {
  SessionWaveform& waveform = frame_.waveform;
  const std::uint32_t row = drawn.model.rows[slot].id;
  const std::uint64_t sample = wv::cursorSampleAtPixel(frame_.view(), pointer_.x, frame_.total);
  waveform.rowFormatTarget.reset();
  if (drawn.model.takesFormat[slot]) {
    waveform.rowFormatTarget = std::pair{frame_.ui.decoders[drawn.decoder].id(), row};
  }
  frame_.app.pickItems(frame_.ui, drawn.decoder, row, groupsOf(*drawn.model.shown), item, sample);
  waveform.trimPoint = frame_.trimmable ? std::optional<std::uint64_t>(sample) : std::nullopt;
  rowMenuOpened_ = true;
  gui_popup::open("row_format_menu", frame_.popupOwner);
}

void GuiApp::DecoderLanes::itemTooltip(const Drawn& drawn, std::size_t slot, const decode::Annotation& item) const {
  const std::string list = drawn.text.listsWords(item) ? drawn.text.wordList(item, kTooltipWordListChars) : std::string();
  if (!list.empty()) {
    wrappedTooltip(list, frame_.sizes.em);
    return;
  }
  const gui_prefs::Preferences& prefs = frame_.app.prefs_;
  const gd::ValueBytes bytes = prefs.showByteValues
                                 ? gd::bytesFrom(*drawn.model.shown, drawn.model.rows[slot].id, item, gd::kMaxValueBytes)
                                 : gd::ValueBytes{};
  const std::vector<gd::ByteValueLine> lines = gd::byteValueLines(bytes.span());
  if (lines.empty()) {
    ImGui::SetTooltip("%s", drawn.text.text(item).c_str());
    return;
  }
  const decode::NumberFormat rowFormat{prefs.hexStyle, frame_.ui.decoders[drawn.decoder].rowDataFormat(item.row)};
  ImGui::BeginTooltip();
  ImGui::TextUnformatted(gd::valueBytesText(bytes.span(), rowFormat).c_str());
  drawByteValueLines(lines, frame_.sizes.em);
  ImGui::EndTooltip();
}

void GuiApp::DecoderLanes::notDrawnTooltip(const Drawn& drawn, std::size_t slot) const {
  const std::vector<wv::RowLayout>& layouts = drawn.picture.rowLayouts;
  const std::string* note = gd::derivationNote(drawn.model.derivation, drawn.model.rows[slot].id);
  const std::string failure = slot < layouts.size() ? layouts[slot].failure : std::string();
  const std::string& reason = note != nullptr ? *note : failure;
  if (reason.empty()) return;
  wrappedTooltip(trf("Not drawn: {}", reason), frame_.sizes.em);
}

}
