/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_diagram.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <format>
#include <numeric>
#include <string_view>
#include <utility>
#include <variant>

#include <diagram_words.h>
#include <text_field.h>

#include "drawn_parts.h"
#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gt = gui_trigger;

using State = TriggerDiagramState;

namespace {

constexpr float kTooltipEm = 26.0f;
constexpr float kLeastPaneEm = 12.0f;
constexpr float kLeastNameEm = 6.0f;
constexpr float kMostNameEm = 16.0f;
constexpr float kMostNameShare = 0.35f;
constexpr float kHintEm = 36.0f;
constexpr float kCountLineEm = 1.3f;
constexpr float kFieldEm = 8.0f;
constexpr float kHatchStepEm = 0.55f;
constexpr float kLeastColumnGapEm = 1.2f;
constexpr float kFlagEm = 1.5f;
constexpr float kDragScrollEm = 1.5f;
constexpr float kGhostAlpha = 0.75f;
constexpr const char* kAddRowList = "rows_to_add";
constexpr const char* kPickLineList = "lines_to_pick";

float em() { return ImGui::GetFontSize(); }

float textWidthOf(std::string_view text) { return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x; }

ImU32 faded(ImVec4 color, float alpha) {
  color.w *= alpha;
  return ImGui::GetColorU32(color);
}

ImU32 opaque(ImGuiCol color) { return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(color)); }

ImU32 faded(ImGuiCol color, float alpha) { return faded(ImGui::GetStyleColorVec4(color), alpha); }

void showTip(const std::string& text) {
  if (text.empty() || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(em() * kTooltipEm);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

class Brush {
 public:
  Brush() : draw_(ImGui::GetWindowDrawList()) {
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
    pixels_ = scale > 0.0f ? scale : 1.0f;
    thick_ = (std::max)(1.0f, std::round(1.8f * em() / kFontSizeBase * pixels_)) / pixels_;
    thin_ = (std::max)(1.0f, std::round(em() / kFontSizeBase * pixels_)) / pixels_;
  }

  ImDrawList* list() const { return draw_; }
  float thin() const { return thin_; }

  void line(float x1, float y1, float x2, float y2, float thickness, ImU32 color) const {
    if (x1 != x2 && y1 != y2) {
      draw_->AddLine(ImVec2(x1, y1), ImVec2(x2, y2), color, thickness);
      return;
    }
    const float half = thickness / 2;
    const ImVec2 min(snap((std::min)(x1, x2) - half), snap((std::min)(y1, y2) - half));
    const ImVec2 size(std::abs(x2 - x1) + thickness, std::abs(y2 - y1) + thickness);
    draw_->AddRectFilled(min, ImVec2(min.x + snap(size.x), min.y + snap(size.y)), color);
  }

  void signal(float x1, float y1, float x2, float y2, ImU32 color) const { line(x1, y1, x2, y2, thick_, color); }

  void dashed(float x, float top, float bottom, ImU32 color) const {
    const float dash = std::round(em() * 0.2f);
    for (float y = top; y < bottom; y += 2 * dash) line(x, y, x, (std::min)(y + dash, bottom), thin_, color);
  }

  void hatch(ImVec2 min, ImVec2 max, float phase, ImU32 fill, ImU32 color) const {
    draw_->AddRectFilled(min, max, fill);
    const float step = em() * kHatchStepEm;
    const float height = max.y - min.y;
    float x = std::ceil((min.x - phase) / step) * step + phase;
    for (; x < max.x + height; x += step) {
      ImVec2 from(x, min.y);
      ImVec2 to(x - height, max.y);
      if (from.x > max.x) from = ImVec2(max.x, min.y + (from.x - max.x));
      if (to.x < min.x) to = ImVec2(min.x, max.y - (min.x - to.x));
      if (from.x > to.x) draw_->AddLine(from, to, color, thin_);
    }
  }

  void centered(float x, float y, std::string_view text, ImU32 color) const {
    const ImVec2 size = ImGui::CalcTextSize(text.data(), text.data() + text.size());
    draw_->AddText(ImVec2(snap(x - size.x / 2), snap(y - size.y / 2)), color, text.data(), text.data() + text.size());
  }

  void centeredIn(float left, float right, float y, const std::string& text, ImU32 color) const {
    if (textWidthOf(text) <= right - left) {
      centered((left + right) / 2, y, text, color);
      return;
    }
    const float top = snap(y - ImGui::GetTextLineHeight() / 2);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::RenderTextEllipsis(draw_, ImVec2(left, top), ImVec2(right, top + ImGui::GetTextLineHeight()), right,
                              text.c_str(), nullptr, nullptr);
    ImGui::PopStyleColor();
  }

  float snap(float value) const { return std::round(value * pixels_) / pixels_; }

 private:
  ImDrawList* draw_;
  float pixels_ = 1.0f;
  float thick_ = 1.0f;
  float thin_ = 1.0f;
};

std::string idOfStep(const gt::StepPlace& place) {
  return place.part ? std::format("{}_{}", place.step, *place.part) : std::to_string(place.step);
}

std::string idOfLine(trigger_row::LineId line, const trigger_row::RowSpec& spec) {
  if (line >= spec.lines.size()) return {};
  const std::uint32_t channel = spec.lines[line].deviceChannel;
  const auto first = std::ranges::find(spec.lines, channel, &trigger_row::Line::deviceChannel) - spec.lines.begin();
  return static_cast<std::size_t>(first) == line ? std::to_string(channel) : std::format("{}.{}", channel, line);
}

std::string idOfRow(const gt::DiagramRow& row, const trigger_row::RowSpec& spec) {
  if (row.line != trigger_row::kNoLine) return std::format("line{}", idOfLine(row.line, spec));
  if (row.channel) return std::format("line{}", *row.channel);
  if (row.decoder) return std::format("decoded{}_{}", row.decoder->decoder, row.decoder->row);
  if (const auto& place = row.missing) {
    return std::format("missing{}_{}{}", idOfStep(place->step), lineRoleId(place->role), place->index);
  }
  std::string id = "bus";
  for (const trigger_row::LineId line : row.bus) id += std::format("_{}", idOfLine(line, spec));
  return id;
}

class TimingPane {
 public:
  TimingPane(TriggerDiagramContext& context, State& state) : context_(context), state_(state) {}

  void preview() {
    preview_ = true;
    refreshDiagram();
    canvas();
  }

  void draw() {
    refreshDiagram();
    titleRow();
    if (state_.diagram.columns.empty() && state_.diagram.rows.empty()) {
      beginning();
    } else {
      canvas();
    }
    footer();
    pickRowLists();
  }

 private:
  const gt::Diagram& diagram() const { return state_.diagram; }
  const gt::DiagramLayout& layout() const { return state_.layout; }
  gt::DiagramEditor editor() const {
    return gt::DiagramEditor(context_.trigger, state_.diagram, currentTranslator(), context_.vocabularies);
  }

  std::vector<gt::Lane> addedLanes() const {
    std::vector<gt::Lane> lanes;
    for (const std::uint32_t channel : state_.addedChannels) {
      if (channel < context_.lanes.size()) lanes.push_back({channel, context_.lanes[channel].name});
    }
    return lanes;
  }

  void refreshDiagram();
  void titleRow();
  void takeButton(const char* label);
  void beginning();
  void addRowButton(const char* id);
  void addRowList();
  void pickRowLists();
  void footer();

  void canvas();
  float widthOfNames() const;
  void refreshLayout();
  gt::DiagramMeasures measures(const State::Frame& frame) const;
  void places();
  void place(std::size_t index);
  void followPointer();
  void plan(const std::optional<gt::DiagramAsk>& ask);
  void apply(const gt::DiagramPlan& plan, const gt::DiagramHit& hit);
  void take(const gt::DiagramPlan& plan);
  void openField(const gt::TimeField& field);
  void keys();
  void scroll();
  void bringIntoView(const gt::Span& across, const gt::Span& rows);

  bool isTabStop(const gt::DiagramPlace& place) const;
  std::string idOf(const gt::DiagramPlace& place) const;
  ImRect boxOf(const gt::DiagramPlace& place) const;
  std::optional<gt::DiagramHit> dropUnderPointer() const;

  struct Picture {
    const gt::Diagram& diagram;
    const gt::DiagramLayout& layout;
    const gt::DiagramGhost* ghost = nullptr;
  };
  Picture picture() const;
  void drawPicture(const Brush& brush);
  void drawSelection(const Brush& brush, std::size_t row);
  void drawRow(const Brush& brush, const Picture& picture, std::size_t row);
  void drawInk(const Brush& brush, const gt::RowInk& ink, std::size_t row, ImU32 color, bool ghost);
  void drawBlocks(const Brush& brush, const Picture& picture);
  void writeBlocks(const Brush& brush, const Picture& picture);
  ImRect boxOf(const gt::PlacedBlock& block) const;
  ImRect freePartOf(ImRect box, const Picture& picture, const gt::DiagramBlock& block) const;
  static bool isGhost(const Picture& picture, const gt::DiagramBlock& block);
  void drawNames();
  void drawColumns(const Brush& brush, const Picture& picture);
  void drawNumber(const Brush& brush, float x, std::size_t step, bool ghost);
  void drawCount(const Brush& brush, float x, std::size_t step);
  void drawTimes(const Brush& brush, const Picture& picture);
  void drawTime(const Brush& brush, const gt::PlacedTime& time, const std::string& text, bool ghost, bool lit);
  void drawFlag(float x);
  void field();

  float rowsClipBottom() const { return std::clamp(timesTop_, rowsClipTop_, (std::max)(rowsClipTop_, viewMax_.y)); }
  float flagTop() const { return timesTop_ + em() * (gt::kTimeLevelEm - kFlagEm) / 2; }
  std::optional<std::size_t> selected() const { return context_.view.marks.selected(); }

  TriggerDiagramContext& context_;
  State& state_;
  bool preview_ = false;

  ImVec2 view_;
  ImVec2 viewMax_;
  float left_ = 0.0f;
  float nameWidth_ = 0.0f;
  float numbersTop_ = 0.0f;
  float rowsTop_ = 0.0f;
  float rowsClipTop_ = 0.0f;
  float timesTop_ = 0.0f;
  float timesHeight_ = 0.0f;
  std::optional<std::size_t> hovered_;
  std::optional<std::size_t> focused_;
  std::optional<std::size_t> pressedByKey_;
};

void TimingPane::refreshDiagram() {
  State::Around around{state_.addedChannels, {}, currentTranslator().language(), context_.wordsVersion};
  const std::vector<gt::Lane> added = addedLanes();
  for (const gt::Lane& lane : added) around.addedNames.emplace_back(lane.name);
  if (state_.source && state_.source->row == context_.trigger.row && state_.source->around == around) return;
  gt::Diagram fresh = gt::diagramOf(context_.trigger.row, currentTranslator(), added, context_.vocabularies);
  const bool sameShape = fresh.columns.size() == state_.diagram.columns.size() &&
                         fresh.rows.size() == state_.diagram.rows.size() &&
                         fresh.arrows.size() == state_.diagram.arrows.size();
  if (!sameShape) state_.gesture = gt::DiagramGesture();
  state_.diagram = std::move(fresh);
  state_.source = State::Source{context_.trigger.row, std::move(around)};
  state_.frame.reset();
  state_.planned.reset();
}

void TimingPane::addRowButton(const char* id) {
  const std::vector<gt::DiagramRow>& rows = diagram().rows;
  const bool any = std::ranges::any_of(context_.lanes, [&](const TriggerLane& lane) {
    return lane.captured && !std::ranges::contains(rows, std::optional(lane.channel), &gt::DiagramRow::channel);
  });
  ImGui::BeginDisabled(context_.readOnly || !any);
  if (ImGui::Button(withId(tr("+ Line"), id).c_str())) openList(context_.view, kAddRowList);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    showTip(any ? tr("Shows one more line, to draw on it") : tr("Every captured line is shown"));
  }
}

void TimingPane::addRowList() {
  if (!beginList(context_.view, kAddRowList)) return;
  std::vector<TriggerLane> free;
  for (const TriggerLane& lane : context_.lanes) {
    if (std::ranges::contains(diagram().rows, std::optional(lane.channel), &gt::DiagramRow::channel)) continue;
    free.push_back(lane);
  }
  if (const TriggerLane* lane = channelList(free, std::nullopt, {}, context_.dark)) {
    state_.addedChannels.push_back(lane->channel);
  }
  endList();
}

void TimingPane::pickRowLists() {
  addRowList();
  for (std::size_t row = 0; row < diagram().rows.size(); ++row) {
    if (!diagram().rows[row].missing) continue;
    if (!beginList(context_.view, std::format("{}{}", kPickLineList, row).c_str())) continue;
    if (const TriggerLane* lane = channelList(context_.lanes, std::nullopt, {}, context_.dark)) {
      take(editor().pickLine(row, {lane->channel, lane->name}));
    }
    endList();
  }
}

void TimingPane::titleRow() {
  const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  ImGui::AlignTextToFramePadding();
  boldText(tr("Trigger pattern"));
  ImGui::SameLine();
  if (drawPatternTabs(state_.graphShown)) context_.tabChanged = true;
  const ImGuiStyle& style = ImGui::GetStyle();
  const auto widthOf = [&style](const char* label) { return ImGui::CalcTextSize(label).x + 2 * style.FramePadding.x; };
  const float ofLine = widthOf(tr("+ Line"));
  const char* const whole = tr("Take from selected signal");
  const char* const brief = tr("From signal");
  ImGui::SameLine();
  if (ImGui::GetCursorPosX() + widthOf(brief) + style.ItemSpacing.x + ofLine > right) ImGui::NewLine();
  const float room = right - ImGui::GetCursorPosX() - ofLine - style.ItemSpacing.x;
  const char* const take = widthOf(whole) <= room ? whole : brief;
  ImGui::SetCursorPosX((std::max)(ImGui::GetCursorPosX(), right - ofLine - style.ItemSpacing.x - widthOf(take)));
  takeButton(take);
  ImGui::SameLine();
  addRowButton("add_row");
}

void TimingPane::takeButton(const char* label) {
  ImGui::BeginDisabled(!context_.takeRefusal.empty());
  if (ImGui::Button(withId(label, "take").c_str())) context_.takeAsked = true;
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    showTip(context_.takeRefusal.empty() ? tr("Makes trigger from edges between cursors") : context_.takeRefusal);
  }
}

float footerHeight() { return ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemSpacing.y; }

void TimingPane::beginning() {
  if (ImGui::BeginChild("canvas", ImVec2(0, -footerHeight()))) {
    const char* hint = tr("Show line, then click it to draw edge or drag along it to draw pulse");
    const float wrap = (std::min)(ImGui::GetContentRegionAvail().x, em() * kHintEm);
    const ImVec2 text = ImGui::CalcTextSize(hint, nullptr, false, wrap);
    const float height = text.y + ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeight();
    const float left = (std::max)(0.0f, (ImGui::GetContentRegionAvail().x - text.x) / 2);
    ImGui::SetCursorPos(ImVec2(left, (std::max)(0.0f, (ImGui::GetContentRegionAvail().y - height) / 2)));
    ImGui::PushTextWrapPos(left + wrap);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(hint);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    const float button = ImGui::CalcTextSize(tr("+ Line")).x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::SetCursorPosX((std::max)(0.0f, (ImGui::GetWindowWidth() - button) / 2));
    addRowButton("add_first_row");
    addRowList();
  }
  ImGui::EndChild();
  state_.help.clear();
  state_.tip.clear();
}

gt::DiagramMeasures TimingPane::measures(const State::Frame& frame) const {
  gt::DiagramMeasures measures;
  measures.em = frame.em;
  measures.width = frame.width;
  measures.rowPitch = frame.rowPitch;
  measures.textWidth = textWidthOf;
  measures.anyTime = tr("any time");
  measures.counts = frame.counts;
  measures.edges = frame.keptEdges;
  measures.keep = frame.keptEdges.empty() ? gt::KeepEdges::No : gt::KeepEdges::PushRight;
  return measures;
}

std::string TimingPane::idOf(const gt::DiagramPlace& place) const {
  if (const auto* step = std::get_if<gt::StepHit>(&place.hit)) return std::format("step{}", step->step);
  if (const auto* none = std::get_if<gt::NoLimitHit>(&place.hit)) return std::format("any_time{}", none->step);
  if (const auto* block = std::get_if<gt::BlockHit>(&place.hit)) {
    return std::format("block{}_{}", diagram().blocks[block->block].step, place.area.top);
  }
  if (const auto* arrow = std::get_if<gt::ArrowHit>(&place.hit)) {
    const gt::DiagramArrow& there = diagram().arrows[arrow->arrow];
    return std::format("time{}_{}", idOfStep(there.place), timeRoleId(there.role));
  }
  const auto& cell = std::get<gt::CellHit>(place.hit);
  constexpr std::array<const char*, 3> kHeights{"top", "middle", "bottom"};
  return std::format("{}/{}{}/{}", idOfRow(diagram().rows[cell.row], context_.trigger.row),
                     cell.cell % 2 == 0 ? "gap" : "at", cell.cell / 2, kHeights[static_cast<std::size_t>(cell.height)]);
}

bool TimingPane::isTabStop(const gt::DiagramPlace& place) const {
  const auto* cell = std::get_if<gt::CellHit>(&place.hit);
  if (cell == nullptr) return !std::holds_alternative<gt::NoLimitHit>(place.hit);
  if (!diagram().rows[cell->row].cells[cell->cell].items.empty()) return true;
  const std::vector<gt::Demand>& demands = diagram().rows[cell->row].cells[cell->cell].demands;
  return cell->height == gt::PointerHeight::Middle &&
         std::ranges::any_of(demands, [](const gt::Demand& demand) { return gt::isEdge(demand.shape); });
}

float TimingPane::widthOfNames() const {
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  float widest = em() * kLeastNameEm;
  for (const gt::DiagramRow& row : diagram().rows) {
    const float chip = row.channel || row.decoder ? channelChipWidth() + gap : 0.0f;
    const bool added = row.channel && std::ranges::contains(state_.addedChannels, *row.channel);
    widest = (std::max)(widest, chip + textWidthOf(row.name) + 2 * gap + (added ? removeButtonWidth() : 0.0f));
  }
  const float most = (std::min)(em() * kMostNameEm, (viewMax_.x - view_.x) * kMostNameShare);
  return std::round((std::max)((std::min)(widest, most), (std::min)(context_.nameWidth, most)));
}

void TimingPane::refreshLayout() {
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  const float right = viewMax_.x - view_.x - nameWidth_;
  const float countLine = context_.counts.empty() ? 0.0f : em() * kCountLineEm;
  const float numbers = em() * (gt::kNumberStripEm + 0.2f) + countLine;
  timesHeight_ = em() * (gt::kTimeLevelEm * static_cast<float>(layout().timeLevels) + 0.3f);
  const float room = viewMax_.y - view_.y - numbers - timesHeight_;
  const float pitch = gt::rowPitchFor(room, diagram().rows.size(), em());
  State::Frame frame{em(), right, pitch, context_.counts, state_.keptEdges, window->ID};
  if (state_.frame != frame) {
    state_.layout = gt::layoutOf(diagram(), measures(frame));
    state_.inks.clear();
    const std::function<float(std::string_view)> width = textWidthOf;
    for (std::size_t row = 0; row < diagram().rows.size(); ++row) {
      state_.inks.push_back(gt::inkOf(diagram(), row, layout(), width));
    }
    state_.ids.clear();
    for (const gt::DiagramPlace& one : layout().places) state_.ids.push_back(window->GetID(idOf(one).c_str()));
    state_.order.resize(layout().places.size());
    std::iota(state_.order.begin(), state_.order.end(), std::size_t{0});
    std::ranges::stable_sort(state_.order, {}, [&](std::size_t index) {
      const gt::DiagramPlace& one = layout().places[index];
      return std::pair(!isTabStop(one), (one.area.left + one.area.right) / 2);
    });
    state_.frame = std::move(frame);
    state_.planned.reset();
    timesHeight_ = em() * (gt::kTimeLevelEm * static_cast<float>(layout().timeLevels) + 0.3f);
  }
  numbersTop_ = view_.y + countLine;
  rowsClipTop_ = view_.y + numbers;
  const std::size_t rows = (std::max)(std::size_t{1}, diagram().rows.size());
  const float rowsHeight = static_cast<float>(rows) * layout().rowPitch;
  rowsTop_ = rowsClipTop_ - ImGui::GetScrollY();
  timesTop_ = rowsTop_ + rowsHeight;
  const bool rowsHaveRoom = viewMax_.y - timesHeight_ - rowsClipTop_ >= layout().rowPitch;
  if (rowsHaveRoom) timesTop_ = (std::min)(timesTop_, viewMax_.y - timesHeight_);
  left_ = view_.x + nameWidth_ - ImGui::GetScrollX();
  ImGui::SetCursorPos(ImVec2(0, 0));
  ImGui::Dummy(ImVec2(nameWidth_ + layout().width(), numbers + rowsHeight + timesHeight_));
}

ImRect TimingPane::boxOf(const gt::DiagramPlace& place) const {
  const float top = place.strip == gt::Strip::Numbers ? numbersTop_
                    : place.strip == gt::Strip::Rows  ? rowsTop_
                                                      : timesTop_;
  return ImRect(left_ + place.area.left, top + place.area.top, left_ + place.area.right, top + place.area.bottom);
}

void TimingPane::place(std::size_t index) {
  const gt::DiagramPlace& there = layout().places[index];
  const ImRect box = boxOf(there);
  const ImGuiID id = state_.ids[index];
  ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, !isTabStop(there));
  const bool shown = ImGui::ItemAdd(box, id);
  ImGui::PopItemFlag();
  if (!shown) return;
  bool over = false;
  bool held = false;
  const bool pressed = ImGui::ButtonBehavior(box, id, &over, &held);
  const ImGuiContext& gui = *ImGui::GetCurrentContext();
  if (over) hovered_ = index;
  if (over && !context_.readOnly && isTabStop(there)) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  if (gui.NavId == id && gui.NavCursorVisible) focused_ = index;
  if (pressed && gui.NavActivateId == id) pressedByKey_ = index;
  if (over && !context_.readOnly && !state_.typing) {
    const bool rests = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
    if ((rests && !state_.actedAt) || state_.tipAtOnce) showTip(state_.tip);
  }
}

void TimingPane::places() {
  const float right = viewMax_.x;
  const auto strip = [&](gt::Strip wanted, float top, float bottom) {
    ImGui::PushClipRect(ImVec2(view_.x + nameWidth_, top), ImVec2(right, bottom), true);
    for (const std::size_t index : state_.order) {
      if (layout().places[index].strip == wanted) place(index);
    }
    ImGui::PopClipRect();
  };
  strip(gt::Strip::Numbers, view_.y, rowsClipTop_);
  strip(gt::Strip::Rows, rowsClipTop_, rowsClipBottom());
  strip(gt::Strip::Times, (std::max)(timesTop_, rowsClipTop_), viewMax_.y);
}

std::optional<gt::DiagramHit> TimingPane::dropUnderPointer() const {
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  if (!ImGui::IsMousePosValid() || mouse.x < view_.x + nameWidth_ || mouse.x >= viewMax_.x) return std::nullopt;
  if (mouse.y < view_.y || mouse.y >= viewMax_.y) return std::nullopt;
  const float x = mouse.x - left_;
  const std::optional<gt::DiagramHit>& from = state_.gesture.from();
  if (mouse.y < rowsClipTop_) return gt::dropAt(layout(), diagram(), gt::Strip::Numbers, x, mouse.y - numbersTop_, from);
  if (mouse.y < timesTop_) return gt::dropAt(layout(), diagram(), gt::Strip::Rows, x, mouse.y - rowsTop_, from);
  return gt::dropAt(layout(), diagram(), gt::Strip::Times, x, mouse.y - timesTop_, from);
}

void TimingPane::plan(const std::optional<gt::DiagramAsk>& ask) {
  if (!ask || (ask->dragged && !ask->to)) {
    state_.planned.reset();
    return;
  }
  const bool sameAsk = state_.planned && state_.planned->ask == *ask;
  if (!sameAsk) {
    State::Planned planned;
    planned.ask = *ask;
    planned.plan = ask->dragged ? editor().drag(ask->from, *ask->to) : editor().click(ask->from);
    if (planned.plan.result == gt::PlanResult::Changes) {
      planned.diagram =
        gt::diagramOf(planned.plan.trigger.row, currentTranslator(), addedLanes(), context_.vocabularies);
    }
    state_.planned = std::move(planned);
    state_.refusal.clear();
    state_.tipAtOnce = false;
  }
  State::Planned& planned = *state_.planned;
  if (planned.plan.result != gt::PlanResult::Changes) return;
  std::vector<float> pointer{ImGui::GetIO().MousePos.x - left_};
  if (ask->dragged) pointer = state_.gesture.places();
  if (focused_) pointer = {boxOf(layout().places[*focused_]).GetCenter().x - left_};
  if (sameAsk && planned.pointer == pointer) return;
  planned.pointer = std::move(pointer);
  planned.ghost = gt::ghostOf({context_.trigger.row, diagram()}, layout().edges,
                              {planned.plan.trigger.row, planned.diagram}, planned.plan.selected, planned.pointer,
                              em() * kLeastColumnGapEm);
  gt::DiagramMeasures exact = measures(*state_.frame);
  exact.edges = planned.ghost.edges;
  exact.keep = gt::KeepEdges::Exactly;
  planned.layout = gt::layoutOf(planned.diagram, exact);
}

void TimingPane::take(const gt::DiagramPlan& plan) {
  if (plan.result == gt::PlanResult::Changes) context_.taken = plan;
  if (plan.selected) {
    context_.view.marks.show(*plan.selected);
    state_.selectedSeen = plan.selected;
    state_.stepToShow = plan.selected;
  }
}

void TimingPane::openField(const gt::TimeField& field) {
  State::Typing typing;
  typing.field = field;
  state_.typing = std::move(typing);
}

void TimingPane::apply(const gt::DiagramPlan& plan, const gt::DiagramHit& hit) {
  if (plan.result == gt::PlanResult::Refused) {
    state_.tipAtOnce = true;
    if (focused_) state_.refusal = plan.text;
    const auto* cell = std::get_if<gt::CellHit>(&hit);
    if (cell != nullptr && diagram().rows[cell->row].missing && !plan.selected) {
      const gt::Span band = layout().band(cell->row);
      context_.view.listMin = ImVec2(ImGui::GetIO().MousePos.x, rowsTop_ + band.left);
      context_.view.listMax = ImVec2(ImGui::GetIO().MousePos.x, rowsTop_ + band.right);
      state_.rowToPick = cell->row;
    }
  }
  if (plan.typeNow) openField(*plan.typeNow);
  take(plan);
}

void TimingPane::followPointer() {
  const ImGuiIO& io = ImGui::GetIO();
  state_.gesture.setThreshold(io.MouseDragThreshold);
  gt::DiagramPointer pointer;
  if (hovered_) pointer.over = layout().places[*hovered_].hit;
  pointer.x = io.MousePos.x - left_;
  pointer.y = io.MousePos.y;
  pointer.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
  pointer.escape = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
  pointer.drop = dropUnderPointer();
  std::optional<gt::DiagramAsk> ask = state_.gesture.follow(pointer);
  if (!ask && focused_) ask = gt::DiagramAsk{layout().places[*focused_].hit, std::nullopt, false};
  plan(ask);
  const bool byKey = pressedByKey_.has_value();
  if (byKey) plan(gt::DiagramAsk{layout().places[*pressedByKey_].hit, std::nullopt, false});
  if (state_.actedAt) {
    const float moved = std::hypot(io.MousePos.x - state_.actedAt->x, io.MousePos.y - state_.actedAt->y);
    if (moved > io.MouseDragThreshold || focused_) state_.actedAt.reset();
  }
  state_.help = gt::diagramHelp(diagram(), ask, currentTranslator());
  state_.tip.clear();
  if (!state_.planned) return;
  const State::Planned& planned = *state_.planned;
  state_.tip = gt::diagramTip(context_.trigger, diagram(), planned.ask, planned.plan, currentTranslator(),
                              context_.vocabularies);
  if (state_.gesture.dragging()) showTip(state_.tip);
  if (!byKey && !state_.gesture.applies()) return;
  if (planned.plan.result == gt::PlanResult::Changes && !byKey) {
    state_.keptEdges = planned.ghost.edges;
    state_.actedAt = io.MousePos;
  }
  apply(planned.plan, planned.ask.from);
}

void TimingPane::keys() {
  if (ImGui::GetIO().WantTextInput) return;
  const std::optional<std::size_t> target = focused_ ? focused_ : hovered_;
  if (!target) return;
  const gt::DiagramHit& hit = layout().places[*target].hit;
  if (ImGui::Shortcut(ImGuiKey_Delete)) {
    const gt::DiagramPlan plan = editor().remove(hit);
    if (plan.result == gt::PlanResult::Refused) {
      state_.refusal = plan.text;
    } else {
      take(plan);
    }
  }
  const std::optional<std::size_t> step = editor().click(hit).selected;
  if (!focused_ || !step) return;
  const auto move = [&](std::size_t to) {
    take(editor().drag(gt::StepHit{*step}, gt::StepHit{to}));
    ImGui::SetFocusID(ImGui::GetID(std::format("step{}", to).c_str()), ImGui::GetCurrentWindow());
  };
  if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_LeftArrow) && *step > 0) move(*step - 1);
  if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_RightArrow) && *step + 1 < context_.trigger.row.steps.size()) {
    move(*step + 1);
  }
}

void TimingPane::drawInk(const Brush& brush, const gt::RowInk& ink, std::size_t row, ImU32 color, bool ghost) {
  const gt::Span band = layout().band(row);
  const float top = rowsTop_ + band.left;
  const float bottom = rowsTop_ + band.right;
  const auto y = [&](float share) { return top + share * (bottom - top); };
  const ImU32 fill = faded(ImGuiCol_Text, context_.dark ? 0.035f : 0.03f);
  const ImU32 stripes = faded(ImGuiCol_Text, context_.dark ? 0.17f : 0.16f);
  const ImU32 problem = ImGui::GetColorU32(errorTextColor(context_.dark));
  for (const gt::Span& span : ink.hatched) {
    brush.hatch(ImVec2(left_ + span.left, top), ImVec2(left_ + span.right, bottom), left_, fill, stripes);
  }
  for (const gt::Span& span : ink.never) {
    brush.list()->AddRectFilled(ImVec2(left_ + span.left, top), ImVec2(left_ + span.right, bottom),
                                faded(errorTextColor(context_.dark), 0.14f));
  }
  for (const gt::Span& span : ink.clocks) {
    const float period = em() * 1.0f;
    const auto pulses = static_cast<int>(span.width() / period);
    const float pulse = span.width() / static_cast<float>((std::max)(1, pulses));
    const ImU32 quiet = faded(ImGuiCol_Text, 0.32f);
    for (int i = 0; i < pulses; ++i) {
      const float x = left_ + span.left + pulse * static_cast<float>(i);
      brush.line(x, bottom, x + pulse / 2, bottom, brush.thin(), quiet);
      brush.line(x + pulse / 2, bottom, x + pulse / 2, top, brush.thin(), quiet);
      brush.line(x + pulse / 2, top, x + pulse, top, brush.thin(), quiet);
      brush.line(x + pulse, top, x + pulse, bottom, brush.thin(), quiet);
    }
  }
  for (const gt::InkLine& line : ink.lines) {
    brush.signal(left_ + line.x1, y(line.y1), left_ + line.x2, y(line.y2), color);
  }
  for (const gt::InkText& value : ink.values) {
    const float left = left_ + value.span.left;
    const float right = left_ + value.span.right;
    const float slant = (std::min)(em() * 0.4f, (right - left) / 2);
    const float middle = y(0.5f);
    const std::array<ImVec2, 6> shape{ImVec2(left, middle),          ImVec2(left + slant, top),
                                      ImVec2(right - slant, top),    ImVec2(right, middle),
                                      ImVec2(right - slant, bottom), ImVec2(left + slant, bottom)};
    brush.list()->AddPolyline(shape.data(), static_cast<int>(shape.size()), color, brush.thin() * 1.6f,
                              ImDrawFlags_Closed);
    brush.centered((left + right) / 2, middle, value.text, ghost ? color : ImGui::GetColorU32(ImGuiCol_Text));
  }
  for (const gt::PlacedItem& item : ink.items) {
    const ItemLook look = ghost             ? ItemLook::Ghost
                          : item.chip.wrong ? ItemLook::Wrong
                          : item.chip.any   ? ItemLook::Any
                                            : ItemLook::Asked;
    drawItemBox(ImVec2(brush.snap(left_ + item.span.left), top), ImVec2(brush.snap(left_ + item.span.right), bottom),
                item.chip.text, look, context_.dark);
  }
  for (const gt::InkText& text : ink.texts) {
    const float middle = left_ + text.span.middle();
    const float half = (std::min)(textWidthOf(text.text) / 2 + em() * 0.35f, text.span.width() / 2);
    const float lineHeight = ImGui::GetTextLineHeight();
    if (text.onPattern) {
      brush.list()->AddRectFilled(ImVec2(middle - half, y(0.5f) - lineHeight / 2),
                                  ImVec2(middle + half, y(0.5f) + lineHeight / 2), opaque(ImGuiCol_WindowBg));
    }
    brush.centered(middle, y(0.5f), text.text,
                   text.problem ? problem
                   : ghost      ? color
                                : ImGui::GetColorU32(ImGuiCol_TextDisabled));
  }
}

TimingPane::Picture TimingPane::picture() const {
  if (!ghostShown(state_)) return {diagram(), layout()};
  return {state_.planned->diagram, state_.planned->layout, &state_.planned->ghost};
}

void TimingPane::drawSelection(const Brush& brush, std::size_t row) {
  if (!selected()) return;
  const std::vector<gt::DiagramCell>& cells = diagram().rows[row].cells;
  const gt::Span band = layout().band(row);
  std::optional<gt::Span> marked;
  const auto paint = [&] {
    if (!marked) return;
    const float pad = std::round(em() * 0.3f);
    const float reach = em() * 0.6f;
    if (marked->width() == 0.0f) marked = gt::Span{marked->left - reach, marked->right + reach};
    brush.list()->AddRectFilled(ImVec2(left_ + marked->left, rowsTop_ + band.left - pad),
                                ImVec2(left_ + marked->right, rowsTop_ + band.right + pad),
                                faded(ImGuiCol_CheckMark, context_.dark ? 0.20f : 0.12f),
                                ImGui::GetStyle().FrameRounding);
    marked.reset();
  };
  for (std::size_t cell = 0; cell < cells.size(); ++cell) {
    const bool its = std::ranges::any_of(
      cells[cell].demands, [&](const gt::Demand& demand) { return demand.place.step.step == *selected(); });
    if (!its) {
      if (cell % 2 == 0) paint();
      continue;
    }
    const float column = cell % 2 != 0 ? layout().column(cell / 2) : 0.0f;
    const gt::PlacedItems* items = cell % 2 != 0 ? layout().itemsAt(row, cell / 2) : nullptr;
    const float reach = em() * 0.3f;
    const gt::Span span = cell % 2 == 0      ? layout().gap(cell / 2)
                          : items == nullptr ? gt::Span{column, column}
                                             : gt::Span{items->left() - reach, column + reach};
    if (marked && span.left <= marked->right) {
      marked->right = (std::max)(marked->right, span.right);
    } else {
      paint();
      marked = span;
    }
  }
  paint();
}

bool TimingPane::isGhost(const Picture& picture, const gt::DiagramBlock& block) {
  return picture.ghost != nullptr && !block.rows.empty() &&
         picture.ghost->changedCells[block.rows.front()][gt::gapCell(block.column)];
}

ImRect TimingPane::boxOf(const gt::PlacedBlock& block) const {
  const float pad = std::round((layout().rowPitch - em() * 2.0f) / 2 - em() * 0.35f);
  return ImRect(left_ + block.area.left + em() * 0.5f, rowsTop_ + block.area.top + pad, left_ + block.area.right,
                rowsTop_ + block.area.bottom - pad);
}

ImRect TimingPane::freePartOf(ImRect box, const Picture& picture, const gt::DiagramBlock& block) const {
  std::optional<gt::Span> best;
  std::optional<gt::Span> run;
  for (const std::size_t row : block.rows) {
    const float top = rowsTop_ + static_cast<float>(row) * layout().rowPitch;
    const gt::Span here{top, top + layout().rowPitch};
    if (here.middle() < box.Min.y || here.middle() > box.Max.y) continue;
    if (!picture.diagram.rows[row].cells[gt::gapCell(block.column)].demands.empty()) {
      run.reset();
      continue;
    }
    run = run ? gt::Span{run->left, here.right} : here;
    if (!best || run->width() > best->width()) best = run;
  }
  if (!best) return box;
  return ImRect(box.Min.x, (std::max)(box.Min.y, best->left), box.Max.x, (std::min)(box.Max.y, best->right));
}

void TimingPane::drawBlocks(const Brush& brush, const Picture& picture) {
  for (const gt::PlacedBlock& placed : picture.layout.blocks) {
    const gt::DiagramBlock& block = picture.diagram.blocks[placed.block];
    const ImRect box = boxOf(placed);
    const float rounding = ImGui::GetStyle().FrameRounding;
    const ImGuiCol outline = selected() == block.step ? ImGuiCol_CheckMark : ImGuiCol_TextDisabled;
    brush.list()->AddRectFilled(box.Min, box.Max, opaque(ImGuiCol_PopupBg), rounding);
    const ImU32 color =
      isGhost(picture, block) ? faded(ImGuiCol_CheckMark, kGhostAlpha) : ImGui::GetColorU32(outline);
    addEdgeCentredOutline(brush.list(), box.Min, box.Max, color, rounding, brush.thin());
  }
}

void TimingPane::writeBlocks(const Brush& brush, const Picture& picture) {
  for (const gt::PlacedBlock& placed : picture.layout.blocks) {
    const gt::DiagramBlock& block = picture.diagram.blocks[placed.block];
    const ImRect box = freePartOf(boxOf(placed), picture, block);
    const auto [min, max] = box;
    const ImU32 color =
      isGhost(picture, block) ? faded(ImGuiCol_CheckMark, kGhostAlpha) : ImGui::GetColorU32(ImGuiCol_Text);
    const float wrap = max.x - min.x - em() * 0.8f;
    const ImVec2 size = ImGui::CalcTextSize(block.text.c_str(), nullptr, false, wrap);
    if (size.y <= max.y - min.y) {
      const ImVec2 at(brush.snap((min.x + max.x - size.x) / 2), brush.snap((min.y + max.y - size.y) / 2));
      const float beside = em() * 0.2f;
      brush.list()->AddRectFilled(ImVec2(at.x - beside, at.y), ImVec2(at.x + size.x + beside, at.y + size.y),
                                  opaque(ImGuiCol_PopupBg));
      brush.list()->AddText(ImGui::GetFont(), em(), at, color, block.text.c_str(), nullptr, wrap);
    } else {
      brush.centeredIn(min.x + em() * 0.4f, max.x - em() * 0.4f, (min.y + max.y) / 2, block.text, color);
    }
  }
}

void TimingPane::drawRow(const Brush& brush, const Picture& picture, std::size_t row) {
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
  if (picture.ghost == nullptr) {
    drawInk(brush, state_.inks[row], row, color, false);
    return;
  }
  const std::optional<std::size_t>& there = picture.ghost->rowBefore[row];
  if (!there) return;
  const std::vector<bool>& changed = picture.ghost->changedCells[row];
  if (!std::ranges::contains(changed, true)) {
    drawInk(brush, state_.inks[*there], *there, color, false);
    return;
  }
  std::vector<bool> same = changed;
  same.flip();
  const std::function<float(std::string_view)> width = textWidthOf;
  drawInk(brush, gt::inkOf(picture.diagram, row, picture.layout, width, &same), *there, color, false);
  const gt::RowInk ink = gt::inkOf(picture.diagram, row, picture.layout, width, &changed);
  const gt::Span band = layout().band(*there);
  const float pad = std::round(em() * 0.3f);
  const ImU32 tint = faded(ImGuiCol_CheckMark, context_.dark ? 0.16f : 0.10f);
  for (const gt::Span& span : ink.covers) {
    brush.list()->AddRectFilled(ImVec2(left_ + span.left, rowsTop_ + band.left - pad),
                                ImVec2(left_ + span.right, rowsTop_ + band.right + pad), tint);
  }
  drawInk(brush, ink, *there, faded(ImGuiCol_CheckMark, kGhostAlpha), true);
}

void TimingPane::drawPicture(const Brush& brush) {
  const Picture picture = this->picture();
  drawColumns(brush, picture);
  ImGui::PushClipRect(ImVec2(view_.x + nameWidth_, rowsClipTop_), ImVec2(viewMax_.x, rowsClipBottom()), true);
  for (std::size_t row = 0; row < diagram().rows.size(); ++row) {
    if (picture.ghost == nullptr) drawSelection(brush, row);
  }
  drawBlocks(brush, picture);
  for (std::size_t row = 0; row < picture.diagram.rows.size(); ++row) drawRow(brush, picture, row);
  writeBlocks(brush, picture);
  ImGui::PopClipRect();
  drawTimes(brush, picture);
}

void TimingPane::drawNames() {
  ImGui::PushClipRect(ImVec2(view_.x, rowsClipTop_), ImVec2(view_.x + nameWidth_, rowsClipBottom()), true);
  ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(view_.x, rowsClipTop_), ImVec2(view_.x + nameWidth_, viewMax_.y),
                                            opaque(ImGuiCol_WindowBg));
  const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
  std::optional<std::uint32_t> unwanted;
  for (std::size_t row = 0; row < diagram().rows.size(); ++row) {
    const gt::DiagramRow& there = diagram().rows[row];
    const gt::Span band = layout().band(row);
    const float middle = rowsTop_ + band.middle();
    const ImVec2 at(view_.x, std::round(middle - ImGui::GetTextLineHeight() / 2));
    float right = view_.x + nameWidth_ - gap;
    ImGui::PushID(idOfRow(there, context_.trigger.row).c_str());
    if (there.missing) {
      ImGui::SetCursorScreenPos(ImVec2(at.x, std::round(middle - ImGui::GetFrameHeight() / 2)));
      if (ImGui::Button(withId(tr("Choose line"), "pick").c_str(), ImVec2(right - at.x, 0))) {
        context_.view.listMin = ImGui::GetItemRectMin();
        context_.view.listMax = ImGui::GetItemRectMax();
        state_.rowToPick = row;
      }
      ImGui::PopID();
      continue;
    }
    const bool added = there.channel && std::ranges::contains(state_.addedChannels, *there.channel);
    const bool unused =
      std::ranges::all_of(there.cells, [](const gt::DiagramCell& cell) { return cell.demands.empty(); });
    const bool blocked = std::ranges::any_of(
      diagram().blocks, [&](const gt::DiagramBlock& block) { return std::ranges::contains(block.rows, row); });
    if (added && unused && !blocked) {
      right -= removeButtonWidth();
      ImGui::SetCursorScreenPos(ImVec2(right, std::round(middle - removeButtonWidth() / 2)));
      if (removeButton("remove", tr("Hide line"))) unwanted = there.channel;
    }
    if (there.channel && *there.channel < context_.lanes.size()) {
      drawChannelChoice(at, channelChipWidth(), *there.channel, there.name, context_.lanes[*there.channel].color,
                        context_.dark, right);
    } else {
      ImVec2 nameAt(view_.x, std::round(middle - ImGui::GetTextLineHeight() / 2));
      if (there.decoder) {
        drawDecoderMark(nameAt, channelChipWidth());
        nameAt.x += channelChipWidth() + gap;
      }
      ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), nameAt, ImVec2(right, nameAt.y + ImGui::GetTextLineHeight()), right,
                                there.name.c_str(), nullptr, nullptr);
    }
    const ImRect box(at.x, at.y, right, at.y + ImGui::GetTextLineHeight());
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(box.Min, box.Max) && !ImGui::IsAnyItemActive()) {
      showTip(there.channel ? trf("{}, channel {}", there.name, *there.channel) : there.name);
    }
    ImGui::PopID();
  }
  if (unwanted) std::erase(state_.addedChannels, *unwanted);
  ImGui::PopClipRect();
}

void TimingPane::drawNumber(const Brush& brush, float x, std::size_t step, bool ghost) {
  const ImVec2 middle(left_ + x, numbersTop_ + em() * gt::kNumberStripEm / 2);
  const float radius = em() * 0.73f;
  const ImU32 accent = ImGui::GetColorU32(ImGuiCol_CheckMark);
  const std::string number = std::to_string(step + 1);
  if (ghost) {
    brush.list()->AddCircleFilled(middle, radius, ImGui::GetColorU32(ImGuiCol_WindowBg));
    brush.list()->AddCircle(middle, radius - brush.thin() / 2, accent, 0, brush.thin());
    brush.centered(middle.x, middle.y, number, accent);
    return;
  }
  if (selected() == step) {
    brush.list()->AddCircleFilled(middle, radius + em() * 0.27f, faded(ImGuiCol_CheckMark, 0.35f));
  }
  brush.list()->AddCircleFilled(middle, radius, accent);
  brush.centered(middle.x, middle.y, number, ImGui::GetColorU32(ImGuiCol_WindowBg));
}

void TimingPane::drawCount(const Brush& brush, float x, std::size_t step) {
  const std::string& text = context_.counts[step];
  const float y = view_.y + em() * kCountLineEm / 2;
  brush.centered(left_ + x, y, text, textColorNeverDimmed());
  if (context_.waitsAt != step) return;
  const float dot = left_ + x - textWidthOf(text) / 2 - em() * 0.65f;
  brush.list()->AddCircleFilled(ImVec2(dot, y), std::round(em() * 0.3f),
                                ImGui::ColorConvertFloat4ToU32(triggerPointColor(context_.dark)));
  const ImVec2 min(dot - em() * 0.5f, view_.y);
  const ImVec2 max(left_ + x + textWidthOf(text) / 2, rowsClipTop_);
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max)) showTip(tr("Trigger waits here"));
}

void TimingPane::drawColumns(const Brush& brush, const Picture& picture) {
  ImGui::PushClipRect(ImVec2(view_.x + nameWidth_, view_.y), viewMax_, true);
  const float top = numbersTop_ + em() * gt::kNumberStripEm;
  const float bottom = timesTop_ + timesHeight_ - em() * 0.3f;
  const std::vector<gt::DiagramColumn>& columns = picture.diagram.columns;
  for (std::size_t column = 0; column < columns.size(); ++column) {
    const gt::DiagramColumn& there = columns[column];
    const float x = picture.layout.column(column);
    if (there.kind == gt::ColumnKind::Run) {
      brush.dashed(left_ + x, rowsClipTop_, bottom, faded(ImGuiCol_TextDisabled, 0.6f));
      brush.centered(left_ + x, numbersTop_ + em() * gt::kNumberStripEm / 2, tr("start"),
                     ImGui::GetColorU32(ImGuiCol_TextDisabled));
    }
    if (there.kind != gt::ColumnKind::Step) continue;
    const auto before = picture.ghost != nullptr ? picture.ghost->columnBefore[column] : std::optional(column);
    if (column + 1 < columns.size()) {
      brush.dashed(left_ + x, top, bottom,
                   before ? ImGui::GetColorU32(ImGuiCol_TextDisabled) : faded(ImGuiCol_CheckMark, kGhostAlpha));
    } else {
      brush.signal(left_ + x, top, left_ + x, flagTop() + em() * kFlagEm - brush.thin(),
                   ImGui::GetColorU32(triggerPointColor(context_.dark)));
    }
    drawNumber(brush, x, there.step, !before || diagram().columns[*before].step != there.step);
    if (picture.ghost == nullptr && there.step < context_.counts.size()) drawCount(brush, x, there.step);
  }
  ImGui::PopClipRect();
}

void TimingPane::drawTime(const Brush& brush, const gt::PlacedTime& time, const std::string& text, bool ghost,
                          bool lit) {
  const float y = timesTop_ + em() * gt::kTimeLevelEm * (static_cast<float>(time.level) + 0.5f);
  const float left = left_ + time.span.left;
  const float right = left_ + time.span.right;
  const ImU32 color = ghost ? faded(ImGuiCol_TextLink, kGhostAlpha) : ImGui::GetColorU32(ImGuiCol_TextLink);
  const float tick = em() * 0.45f;
  const float head = em() * 0.4f;
  brush.line(left, y - tick, left, y + tick, brush.thin(), color);
  brush.line(right, y - tick, right, y + tick, brush.thin(), color);
  brush.line(left, y, right, y, brush.thin(), color);
  brush.list()->AddTriangleFilled(ImVec2(left + 1, y), ImVec2(left + head, y + head * 0.55f),
                                  ImVec2(left + head, y - head * 0.55f), color);
  brush.list()->AddTriangleFilled(ImVec2(right - 1, y), ImVec2(right - head, y - head * 0.55f),
                                  ImVec2(right - head, y + head * 0.55f), color);
  const float half = em() * 0.78f;
  const ImVec2 min(brush.snap(left_ + time.label.left), brush.snap(y - half));
  const ImVec2 max(brush.snap(left_ + time.label.right), brush.snap(y + half));
  const float rounding = ImGui::GetStyle().FrameRounding;
  brush.list()->AddRectFilled(min, max, opaque(ImGuiCol_WindowBg), rounding);
  if (!ghost) brush.list()->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_Header), rounding);
  if (lit) brush.list()->AddRectFilled(min, max, ImGui::GetColorU32(ImGuiCol_Header), rounding);
  addEdgeCentredOutline(brush.list(), min, max, color, rounding, brush.thin());
  const float pad = em() * 0.3f;
  brush.centeredIn(min.x + pad, max.x - pad, y, text, ghost ? color : ImGui::GetColorU32(ImGuiCol_Text));
}

void TimingPane::drawFlag(float x) {
  drawTriggerFlag(ImVec2(left_ + x, flagTop()), flagTop() + em() * kFlagEm, tr("Trigger"), context_.dark);
}

void TimingPane::drawTimes(const Brush& brush, const Picture& picture) {
  ImGui::PushClipRect(ImVec2(view_.x + nameWidth_, (std::max)(timesTop_, rowsClipTop_)), viewMax_, true);
  if (!picture.diagram.columns.empty()) drawFlag(picture.layout.column(picture.diagram.columns.size() - 1));
  const std::optional<std::size_t> pointed = focused_ ? focused_ : hovered_;
  const std::optional<gt::DiagramHit> hit =
    pointed && !context_.readOnly ? std::optional(layout().places[*pointed].hit) : std::nullopt;
  for (const gt::PlacedTime& time : picture.layout.times) {
    if (time.arrow) {
      const bool ghost = picture.ghost != nullptr && picture.ghost->changedArrows[*time.arrow];
      const bool lit = picture.ghost == nullptr &&
                       (hit == gt::DiagramHit(gt::ArrowHit{*time.arrow}) || selected() == time.step);
      drawTime(brush, time, picture.diagram.arrows[*time.arrow].text, ghost, lit);
    } else if (hit == gt::DiagramHit(gt::NoLimitHit{time.step})) {
      drawTime(brush, time, tr("any time"), true, false);
    }
  }
  ImGui::PopClipRect();
}

void TimingPane::field() {
  if (!state_.typing) return;
  State::Typing& typing = *state_.typing;
  const auto found = std::ranges::find_if(layout().times, [&](const gt::PlacedTime& time) {
    if (!time.arrow) return time.step == typing.field.place.step && typing.field.role == gt::TimeRole::Within;
    const gt::DiagramArrow& arrow = diagram().arrows[*time.arrow];
    return arrow.place == typing.field.place &&
           (arrow.role == typing.field.role || arrow.highRole == typing.field.role);
  });
  if (found == layout().times.end() || context_.readOnly) {
    state_.typing.reset();
    return;
  }
  if (!typing.focusAsked && !typing.wasActive && typing.problem.empty()) {
    const std::string shown = found->arrow ? diagram().arrows[*found->arrow].text : std::string();
    std::snprintf(typing.text.data(), typing.text.size(), "%s", shown.c_str());
  }
  const float width = (std::max)(found->label.width(), em() * kFieldEm);
  const float most = (std::max)(view_.x + nameWidth_, viewMax_.x - width);
  const float x = std::clamp(left_ + found->label.middle() - width / 2, view_.x + nameWidth_, most);
  const float y = timesTop_ + em() * gt::kTimeLevelEm * (static_cast<float>(found->level) + 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(std::round(x), std::round(y - ImGui::GetFrameHeight() / 2)));
  ImGui::SetNextItemWidth(width);
  if (!typing.focusAsked) {
    ImGui::SetKeyboardFocusHere();
    typing.focusAsked = true;
  }
  const ImGuiInputTextFlags flags = typing.problem.empty() ? ImGuiInputTextFlags_AutoSelectAll : 0;
  const gui_text_field::Commit commit = gui_text_field::committedInputText(
    withId("", "typed_time").c_str(), typing.text.data(), typing.text.size(), flags, "< 5 ms");
  const ImVec2 below(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + em() * 0.2f);
  const bool active = ImGui::IsItemActive();
  if (commit != gui_text_field::Commit::None) {
    const gt::DiagramPlan plan = editor().type(typing.field, typing.text.data());
    if (plan.result != gt::PlanResult::Refused) {
      take(plan);
      state_.typing.reset();
      return;
    }
    if (commit == gui_text_field::Commit::FocusLeft) {
      state_.refusal = trf("Not changed: {}", plan.text);
      state_.typing.reset();
      return;
    }
    typing.problem = plan.text;
    typing.focusAsked = false;
    typing.wasActive = false;
  } else if (active) {
    typing.wasActive = true;
  } else if (typing.wasActive) {
    state_.typing.reset();
    return;
  }
  if (typing.problem.empty()) return;
  ImGui::SetNextWindowPos(below);
  if (!ImGui::BeginTooltip()) return;
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(context_.dark));
  ImGui::PushTextWrapPos(em() * kTooltipEm);
  ImGui::TextUnformatted(typing.problem.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
  ImGui::EndTooltip();
}

void TimingPane::scroll() {
  if (selected() != state_.selectedSeen) {
    state_.selectedSeen = selected();
    state_.stepToShow = selected();
  }
  if (state_.gesture.dragging()) {
    const float mouse = ImGui::GetIO().MousePos.x;
    const float edge = em() * kDragScrollEm;
    const float speed = em() * 40.0f * ImGui::GetIO().DeltaTime;
    if (mouse > viewMax_.x - edge) ImGui::SetScrollX(ImGui::GetScrollX() + speed);
    if (mouse < view_.x + nameWidth_ + edge) ImGui::SetScrollX((std::max)(0.0f, ImGui::GetScrollX() - speed));
  }
  if (focused_ && state_.ids[*focused_] != state_.focusSeen && !context_.taken) {
    const gt::DiagramPlace& place = layout().places[*focused_];
    const gt::Span rows = place.strip == gt::Strip::Rows ? gt::Span{place.area.top, place.area.bottom} : gt::Span{};
    bringIntoView({place.area.left, place.area.right}, rows);
  }
  state_.focusSeen = focused_ ? state_.ids[*focused_] : 0;
  const bool newStepIsNotDrawnYet = context_.taken.has_value();
  if (!state_.stepToShow || newStepIsNotDrawnYet) return;
  std::optional<gt::Span> across;
  gt::Span rows;
  for (std::size_t column = 0; column < diagram().columns.size(); ++column) {
    if (diagram().columns[column].step != *state_.stepToShow) continue;
    if (!across) across = layout().gap(column);
    across->right = column + 1 < diagram().columns.size() ? layout().column(column) + em() * 2.0f : layout().width();
  }
  for (std::size_t row = diagram().rows.size(); row-- > 0;) {
    const bool its = std::ranges::any_of(diagram().rows[row].cells, [&](const gt::DiagramCell& cell) {
      return std::ranges::any_of(cell.demands, [&](const gt::Demand& demand) {
        return demand.place.step.step == *state_.stepToShow &&
               (demand.place.role == gt::LineRole::Main || demand.place.role == gt::LineRole::Decoder);
      });
    });
    const float top = static_cast<float>(row) * layout().rowPitch;
    if (its) rows = {top, top + layout().rowPitch};
  }
  state_.stepToShow.reset();
  if (across) bringIntoView(*across, rows);
}

void TimingPane::bringIntoView(const gt::Span& across, const gt::Span& rows) {
  const float room = viewMax_.x - view_.x - nameWidth_;
  const float x = ImGui::GetScrollX();
  if (across.left < x || across.width() > room) {
    ImGui::SetScrollX(across.left);
  } else if (across.right > x + room) {
    ImGui::SetScrollX(across.right - room);
  }
  if (rows.width() <= 0.0f) return;
  const float height = rowsClipBottom() - rowsClipTop_;
  const float y = ImGui::GetScrollY();
  if (rows.left < y || rows.width() > height) {
    ImGui::SetScrollY(rows.left);
  } else if (rows.right > y + height) {
    ImGui::SetScrollY(rows.right - height);
  }
}

void TimingPane::canvas() {
  const ImGuiWindowFlags flags = ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoSavedSettings;
  const float below = preview_ ? 0.0f : footerHeight();
  if (ImGui::BeginChild("canvas", ImVec2(0, -below), ImGuiChildFlags_None, flags)) {
    const ImGuiWindow* window = ImGui::GetCurrentWindow();
    view_ = window->InnerRect.Min;
    viewMax_ = window->InnerRect.Max;
    nameWidth_ = widthOfNames();
    refreshLayout();
    if (preview_) {
      drawPicture(Brush());
      drawNames();
      ImGui::EndChild();
      return;
    }
    ImGui::BeginDisabled(context_.readOnly);
    places();
    if (!context_.readOnly) {
      followPointer();
      keys();
    } else {
      state_.gesture = gt::DiagramGesture();
      state_.planned.reset();
      state_.tip.clear();
      state_.help = tr("Trigger can be changed again when capture is over.");
    }
    const Brush brush;
    drawPicture(brush);
    drawNames();
    if (focused_) {
      ImGui::RenderNavCursor(boxOf(layout().places[*focused_]), state_.ids[*focused_],
                             ImGuiNavRenderCursorFlags_Compact);
    }
    if (!context_.taken) field();
    ImGui::EndDisabled();
    scroll();
    const bool leaves = !ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                        !state_.gesture.dragging() && !state_.typing && !context_.taken;
    if (leaves) state_.keptEdges.clear();
  }
  ImGui::EndChild();
  if (state_.rowToPick) {
    ImGui::OpenPopup(std::format("{}{}", kPickLineList, *state_.rowToPick).c_str());
    state_.rowToPick.reset();
  }
}

void TimingPane::footer() {
  const ImVec2 at(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y);
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = ImGui::GetTextLineHeight();
  ImGui::Dummy(ImVec2(width, height));
  const bool pointed = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
  const Brush brush;
  const ImU32 muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
  const float gap = em() * 0.6f;
  const float sample = em() * 2.0f;
  const std::array<const char*, 2> legend{tr("must stay so"), tr("any level")};
  const float legendWidth = 2 * (sample + gap) + ImGui::CalcTextSize(legend[0]).x + 2 * em() +
                            ImGui::CalcTextSize(legend[1]).x + 2 * em();
  const bool refused = !state_.refusal.empty();
  const std::string& help = refused ? state_.refusal : state_.help;
  const float helpWidth = ImGui::CalcTextSize(help.c_str()).x;
  if (pointed && helpWidth > width) showTip(help);
  float left = at.x;
  if (legendWidth + helpWidth <= width) {
    const float middle = at.y + height / 2;
    brush.signal(left, middle, left + sample, middle, ImGui::GetColorU32(ImGuiCol_Text));
    left += sample + gap;
    brush.list()->AddText(ImVec2(left, at.y), muted, legend[0]);
    left += ImGui::CalcTextSize(legend[0]).x + 2 * em();
    brush.hatch(ImVec2(left, at.y + height * 0.1f), ImVec2(left + sample, at.y + height * 0.9f), left,
                faded(ImGuiCol_Text, 0.03f), faded(ImGuiCol_Text, 0.22f));
    left += sample + gap;
    brush.list()->AddText(ImVec2(left, at.y), muted, legend[1]);
  }
  const float helpLeft = (std::max)(at.x, at.x + width - helpWidth);
  ImGui::PushStyleColor(ImGuiCol_Text, refused ? errorTextColor(context_.dark)
                                               : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::RenderTextEllipsis(brush.list(), ImVec2(helpLeft, at.y), ImVec2(at.x + width, at.y + height), at.x + width,
                            help.c_str(), nullptr, nullptr);
  ImGui::PopStyleColor();
}

}

bool ghostShown(const TriggerDiagramState& state) {
  return state.planned && state.planned->plan.result == gt::PlanResult::Changes && !state.typing && !state.actedAt;
}

float leastTriggerDiagramHeight() { return em() * kLeastPaneEm; }

void drawTriggerDiagram(TriggerDiagramContext& context, TriggerDiagramState& state) {
  if (state.graphShown) {
    state.gesture = gt::DiagramGesture();
    state.planned.reset();
    state.typing.reset();
    state.keptEdges.clear();
    drawTriggerGraph(context, state.graphShown, state.graph);
    return;
  }
  TimingPane(context, state).draw();
}

void drawTriggerPreview(TriggerDiagramContext& context, TriggerDiagramState& state) {
  TimingPane(context, state).preview();
}

}
