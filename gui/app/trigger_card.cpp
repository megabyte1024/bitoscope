/*
 * SPDX-License-Identifier: MIT
 */

#include "trigger_card.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <expected>
#include <format>
#include <string_view>
#include <utility>
#include <variant>

#include <asked_text.h>
#include <count_text.h>
#include <decoded_edit.h>
#include <duration_text.h>
#include <item_text.h>
#include <message_text.h>
#include <numbers_as_text.h>
#include <text_field.h>
#include <trigger_sentence.h>
#include <value_text.h>

#include "drawn_parts.h"
#include "tr.h"
#include "trigger_drawing.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gt = gui_trigger;
namespace row = trigger_row;

using gt::LineRole;
using gt::StepKind;
using gt::StepPlace;
using gt::TimeRole;
using gt::ValueRule;
using trigger_file::TriggerFile;
using State = TriggerViewState;

namespace {

constexpr float kTooltipEm = 26.0f;
constexpr float kWidestNameEm = 22.0f;
constexpr float kLimitFieldEm = 4.4f;
constexpr float kNarrowestLimitFieldEm = 3.6f;
constexpr float kMostChipLines = 3.0f;
constexpr const char* kDraggedBit = "trigger_bit";

float em() { return ImGui::GetFontSize(); }

void tooltip(const std::string& text) {
  if (text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
  if (!ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(em() * kTooltipEm);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

std::string twoLines(const std::string& first, const std::string& second) {
  return first.empty() || second.empty() ? first + second : std::format("{}\n{}", first, second);
}

void quietText(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

void errorText(const std::string& message, bool dark, float width) {
  const std::string text = trigger_sentence::withUnitsKept(message);
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

ImVec2 quietPadding() { return ImVec2(std::round(em() * 0.27f), std::round(em() * 0.1f)); }

float quietWidth(const char* label) { return ImGui::CalcTextSize(label).x + 2 * quietPadding().x; }

void pushQuietStyle(ImGuiCol textColor) {
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, quietPadding());
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(textColor));
}

void popQuietStyle() {
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar();
}

bool quietButton(const char* label, const char* id, const char* tip) {
  pushQuietStyle(ImGuiCol_TextDisabled);
  const bool pressed = ImGui::Button(withId(label, id).c_str());
  popQuietStyle();
  tooltip(tip);
  return pressed;
}

enum class Mark { Up, Down, Cross };

float markWidth() { return std::round(em() * 1.2f); }

float markDrop() { return std::floor((ImGui::GetFrameHeight() - markWidth()) / 2); }

bool markButton(const char* id, Mark mark, const char* tip) {
  pushQuietStyle(ImGuiCol_TextDisabled);
  const float edge = markWidth();
  const bool pressed = ImGui::Button(withId("", id).c_str(), ImVec2(edge, edge));
  popQuietStyle();
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 middle(min.x + edge * 0.5f, min.y + edge * 0.5f);
  const ImU32 color = ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_TextDisabled);
  const float half = std::round(em() * 0.24f);
  const float thickness = (std::max)(1.0f, 1.5f * em() / kFontSizeBase);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (mark == Mark::Cross) {
    draw->AddLine(ImVec2(middle.x - half, middle.y - half), ImVec2(middle.x + half, middle.y + half), color, thickness);
    draw->AddLine(ImVec2(middle.x - half, middle.y + half), ImVec2(middle.x + half, middle.y - half), color, thickness);
  } else {
    const float tipY = middle.y + (mark == Mark::Up ? -half : half) * 0.6f;
    const float endY = middle.y + (mark == Mark::Up ? half : -half) * 0.6f;
    const std::array<ImVec2, 3> arrow{ImVec2(middle.x - half * 1.2f, endY), ImVec2(middle.x, tipY),
                                      ImVec2(middle.x + half * 1.2f, endY)};
    draw->AddPolyline(arrow.data(), static_cast<int>(arrow.size()), color, thickness, ImDrawFlags_None);
  }
  tooltip(tip);
  return pressed;
}

class Flow {
 public:
  Flow(float left, float right) : left_(left), right_(right) {}

  void next(float width) {
    const float gap = std::round(em() * 0.2f);
    if (!first_ && ImGui::GetItemRectMax().x + gap + width <= right_) {
      ImGui::SameLine(0, gap);
      atLineStart_ = false;
    } else {
      ImGui::SetCursorScreenPos(ImVec2(left_, ImGui::GetCursorScreenPos().y));
      atLineStart_ = true;
      drop_ = 0.0f;
    }
    first_ = false;
  }

  void nextQuiet(const char* label) {
    next(quietWidth(label) - quietPadding().x);
    if (atLineStart_) {
      ImGui::SetCursorScreenPos(ImVec2(left_ - quietPadding().x, ImGui::GetCursorScreenPos().y));
    } else {
      dropCursor(drop_);
    }
  }

  void nextAtRight(float width) {
    const bool beside = !first_ && ImGui::GetItemRectMax().x + width <= right_;
    if (beside) ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(right_ - width, ImGui::GetCursorScreenPos().y));
    first_ = false;
  }

  float width() const { return right_ - left_; }

  void lineHasFrames() { drop_ = ImGui::GetStyle().FramePadding.y - quietPadding().y; }
  void lineIsText() { drop_ = -quietPadding().y; }

  static void dropCursor(float by) {
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, ImGui::GetCursorScreenPos().y + by));
  }

 private:
  float left_;
  float right_;
  bool first_ = true;
  bool atLineStart_ = true;
  float drop_ = 0.0f;
};

template <std::size_t N>
std::optional<int> choiceCombo(const char* id, const std::array<const char*, N>& texts, int current,
                               const std::string& tip = {}) {
  std::optional<int> picked;
  const char* shown = texts[static_cast<std::size_t>(current)];
  const float room = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x;
  const bool cut = ImGui::CalcTextSize(shown).x > room;
  if (ImGui::BeginCombo(withId("", id).c_str(), "")) {
    for (int i = 0; i < static_cast<int>(N); ++i) {
      ImGui::PushID(i);
      const std::string choice = withId(texts[static_cast<std::size_t>(i)], "choice");
      if (ImGui::Selectable(choice.c_str(), i == current) && i != current) picked = i;
      ImGui::PopID();
      if (i == current) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  } else {
    tooltip(twoLines(cut ? shown : "", tip));
  }
  if (ImGui::BeginComboPreview()) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float right = at.x + room;
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(right, at.y + ImGui::GetTextLineHeight()), right,
                              shown, nullptr, nullptr);
    ImGui::EndComboPreview();
  }
  return picked;
}

const row::BusValue* valueAt(const row::RowSpec& spec, const StepPlace& place) {
  const row::Pattern* pattern = gt::patternAt(spec, place);
  return pattern != nullptr && pattern->value ? &*pattern->value : nullptr;
}

bool isUpsideDown(const row::RowSpec& spec, const StepPlace& place) {
  const std::vector<gt::LineFact> lines = gt::linesAt(spec, place, LineRole::Main);
  const auto kind = gt::kindAt(spec, place);
  if (lines.empty() || (kind != StepKind::Edge && kind != StepKind::Pulse && kind != StepKind::Interval)) return false;
  return lines[0].edge == row::EdgeKind::Falling || lines[0].level == row::Level::Low;
}

const char* idOf(LineRole role) {
  switch (role) {
    case LineRole::Main:
      return "main";
    case LineRole::AtEdge:
      return "with";
    case LineRole::Bus:
      return "bus";
    case LineRole::Data:
      return "data";
    case LineRole::Counted:
      return "counted";
    case LineRole::While:
      return "while";
    case LineRole::Without:
      return "without";
    case LineRole::Decoder:
      return "decoder";
  }
  return "";
}

const char* idOf(TimeRole role) {
  switch (role) {
    case TimeRole::Main:
      return "time";
    case TimeRole::WidthLow:
      return "width_low";
    case TimeRole::WidthHigh:
      return "width_high";
    case TimeRole::Pause:
      return "pause";
    case TimeRole::Setup:
      return "setup";
    case TimeRole::Hold:
      return "hold";
    case TimeRole::AllWithin:
      return "all_within";
    case TimeRole::Read:
      return "read";
    case TimeRole::Within:
      return "within";
    case TimeRole::NotBefore:
      return "not_before";
  }
  return "";
}

float kindArrowWidth() { return ImGui::GetStyle().ItemInnerSpacing.x + std::round(em() * 0.6f); }

float kindLeft() { return std::round(em() * 2.6f); }

bool keyboardCameTo(const ImRect& card) {
  const ImGuiContext& gui = *ImGui::GetCurrentContext();
  ImGuiWindow* window = ImGui::GetCurrentWindow();
  if (gui.NavJustMovedToId == 0 || gui.NavWindow != window) return false;
  return card.Contains(ImGui::WindowRectRelToAbs(window, window->NavRectRel[ImGuiNavLayer_Main]).GetCenter());
}

class CardParts {
 public:
  CardParts(TriggerViewContext& context, std::size_t step) : context_(context), step_(step) {}

  void card();
  void connector();

 private:
  const row::RowSpec& spec() const { return context_.trigger.row; }
  TriggerViewState& state() { return context_.state; }
  void edit(TriggerEdit change) { context_.edits.push_back(std::move(change)); }
  bool moreIsOpen() const { return context_.state.marks.moreIsOpen(step_); }

  void countLine();
  void goToLeft() { ImGui::SetCursorScreenPos(ImVec2(fieldLeft_, ImGui::GetCursorScreenPos().y)); }
  float wholeWidth() const { return columns_.stacked ? columns_.first : columns_.first + gap_ + columns_.second; }
  void firstField();
  void secondField();
  void wholeField();
  void rowLabel(const char* text, const char* tip = "");
  void caption(const char* text);
  void removeAtEnd(const char* id, const char* tip, TriggerEdit change);

  const TriggerLane* laneOf(row::LineId line) const;
  std::vector<std::uint32_t> channelsAt(const StepPlace& place, LineRole role) const;
  const TriggerLane* lineList(std::optional<std::uint32_t> current, std::span<const std::uint32_t> taken) {
    return channelList(context_.lanes, current, taken, context_.dark);
  }
  void lineCombo(const gt::LinePlace& place, const gt::LineFact& fact);
  void lineRow(const gt::LinePlace& place, const gt::LineFact& fact);
  void lineRows(const StepPlace& place, LineRole role);
  void lineAdder(Flow& flow, const char* label, const char* id, const StepPlace& place, LineRole role, const char* tip);

  using Taken = std::expected<void, std::string>;
  const gui_text_field::CheckedField& typedField(const StepPlace& place, const char* id, const std::string& value,
                                                 const std::string& tip, const gui_text_field::CheckedField::Take& take,
                                                 const char* hint = "");
  const gui_text_field::CheckedField& timeField(const StepPlace& place, TimeRole role, const char* hint = "",
                                                const char* tip = "");
  Taken takeTime(const StepPlace& place, TimeRole role, std::string_view text);
  bool timeIsShown(const StepPlace& place, TimeRole role) const;
  void limit(Flow& flow, const char* label, TimeRole role, const char* tip);
  void limitAdder(Flow& flow, const char* label, const StepPlace& place, TimeRole role, const char* tip);

  void kindButton(const StepPlace& place, float left, float right);
  void plainFields(const StepPlace& place);
  void widthFields(const StepPlace& place);
  void patternFields(const StepPlace& place);
  void countFields(const StepPlace& place);
  void numberField(const StepPlace& place, const char* id, bool high);
  void valueFields(const StepPlace& place);
  void bitChips(const StepPlace& place, const row::BusValue& value);
  void bitPopup(const StepPlace& place);
  void readFields(const StepPlace& place);
  void decodedFields(const StepPlace& place);
  void decoderCombo(const StepPlace& place);
  void decoderList(const StepPlace& place, const std::vector<gt::DecoderChoice>& choices);
  void decodedRowCombo(const StepPlace& place, const row::DecodedStep& step);
  void itemsField(const StepPlace& place, const row::DecodedStep& step);
  void itemChips(const std::vector<gt::ItemChip>& chips);
  void markMistake(const std::string& text, const trigger_items::Mistake& mistake);
  void askedNumberFields(const StepPlace& place, const row::DecodedStep& step);
  void numberLimit(const StepPlace& place, const trigger_items::AskedNumber& asked, bool second);
  void beginningFields(const StepPlace& place, const row::DecodedStep& step);
  void beginningNumber(const StepPlace& place, const char* id, std::uint64_t shown, std::uint64_t most, bool every);
  void noteItems(const std::string& shown) { state().itemsShown.push_back(std::format("{}: {}", step_ + 1, shown)); }
  void adders(Flow& flow, const StepPlace& place);
  bool hasMore(const StepPlace& place) const;
  void problems();
  void bottomRow();
  float marksWidth() const { return markWidth() * (spec().steps.size() > 1 ? 3.0f : 1.0f); }
  bool marksFitBesideKind(float kindLeft) const;
  void marks();

  TriggerViewContext& context_;
  std::size_t step_;
  gt::CardColumns columns_;
  float gap_ = 0.0f;
  float cardLeft_ = 0.0f;
  float cardRight_ = 0.0f;
  float fieldLeft_ = 0.0f;
  float textLeft_ = 0.0f;
};

void CardParts::firstField() {
  goToLeft();
  ImGui::SetNextItemWidth(columns_.first);
}

void CardParts::secondField() {
  if (columns_.stacked) {
    goToLeft();
  } else {
    ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(fieldLeft_ + columns_.first + gap_, ImGui::GetCursorScreenPos().y));
  }
  ImGui::SetNextItemWidth(columns_.second);
}

void CardParts::wholeField() {
  goToLeft();
  ImGui::SetNextItemWidth(wholeWidth());
}

void CardParts::rowLabel(const char* text, const char* tip) {
  goToLeft();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float width = ImGui::CalcTextSize(text).x;
  const bool cut = width > columns_.first;
  const float right = at.x + columns_.first;
  const float pad = ImGui::GetStyle().FramePadding.y;
  ImGui::Dummy(ImVec2(columns_.first, ImGui::GetFrameHeight()));
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(at.x, at.y + pad), ImVec2(right, at.y + pad + em()),
                            right, text, nullptr, nullptr);
  tooltip(twoLines(cut ? text : "", tip));
}

void CardParts::caption(const char* text) {
  goToLeft();
  quietText(text);
}

void CardParts::removeAtEnd(const char* id, const char* tip, TriggerEdit change) {
  ImGui::SameLine(0, 0);
  ImGui::SetCursorScreenPos(ImVec2(fieldLeft_ + wholeWidth(), ImGui::GetCursorScreenPos().y + markDrop()));
  if (markButton(id, Mark::Cross, tip)) edit(std::move(change));
}

const TriggerLane* CardParts::laneOf(row::LineId line) const {
  if (line >= spec().lines.size()) return nullptr;
  const std::uint32_t channel = spec().lines[line].deviceChannel;
  return channel < context_.lanes.size() ? &context_.lanes[channel] : nullptr;
}

std::vector<std::uint32_t> CardParts::channelsAt(const StepPlace& place, LineRole role) const {
  std::vector<std::uint32_t> channels;
  for (const gt::LineFact& fact : gt::linesAt(spec(), place, role)) {
    if (const TriggerLane* lane = laneOf(fact.line)) channels.push_back(lane->channel);
  }
  return channels;
}

void CardParts::lineCombo(const gt::LinePlace& place, const gt::LineFact& fact) {
  const TriggerLane* lane = laneOf(fact.line);
  const float width = ImGui::CalcItemWidth();
  const bool arrow = !columns_.stacked;
  if (ImGui::BeginCombo(withId("", "line").c_str(), "",
                        ImGuiComboFlags_HeightLarge | (arrow ? 0 : ImGuiComboFlags_NoArrowButton))) {
    const std::vector<std::uint32_t> taken = channelsAt(place.step, place.role);
    const TriggerLane* picked =
      lineList(lane != nullptr ? std::optional(lane->channel) : std::nullopt, taken);
    if (picked != nullptr && picked != lane) {
      edit([place, picked](TriggerFile& t, State&) {
        return gt::setLine(t, place, {picked->channel, picked->name});
      });
    }
    ImGui::EndCombo();
  } else if (lane != nullptr) {
    tooltip(trf("{}, channel {}", lane->name, lane->channel));
  }
  const float right =
    ImGui::GetItemRectMin().x + width - (arrow ? ImGui::GetFrameHeight() : ImGui::GetStyle().FramePadding.x);
  if (ImGui::BeginComboPreview()) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (lane != nullptr) {
      drawChannelChoice(at, channelChipWidth(), lane->channel, lane->name, lane->color, context_.dark, right);
    } else {
      quietText(tr("Choose line"));
    }
    ImGui::EndComboPreview();
  }
}

void CardParts::lineRow(const gt::LinePlace& place, const gt::LineFact& fact) {
  ImGui::PushID(idOf(place.role));
  ImGui::PushID(static_cast<int>(place.index));
  const bool two = fact.level || fact.edge;
  if (two) {
    firstField();
  } else {
    wholeField();
  }
  lineCombo(place, fact);
  const bool canGo = gt::lineCanGo(spec(), place);
  const auto remove = [&] {
    if (!canGo) return;
    removeAtEnd("remove", tr("Remove line"), [place](TriggerFile& t, State&) {
      return gt::removeLine(t, place);
    });
  };
  if (!two || columns_.stacked) remove();
  if (fact.level) {
    const bool stays = place.role == LineRole::While;
    const std::array<const char*, 2> texts{stays ? tr("stays low") : tr("low"), stays ? tr("stays high") : tr("high")};
    secondField();
    if (const auto picked = choiceCombo("level", texts, static_cast<int>(*fact.level))) {
      edit([place, picked](TriggerFile& t, State&) {
        return gt::setLevel(t, place, static_cast<row::Level>(*picked));
      });
    }
  }
  if (fact.edge) {
    const std::array<const char*, 3> texts{tr("rising"), tr("falling"), tr("either")};
    secondField();
    if (const auto picked = choiceCombo("edge", texts, static_cast<int>(*fact.edge))) {
      edit([place, picked](TriggerFile& t, State&) {
        return gt::setEdge(t, place, static_cast<row::EdgeKind>(*picked));
      });
    }
  }
  if (two && !columns_.stacked) remove();
  ImGui::PopID();
  ImGui::PopID();
}

void CardParts::lineRows(const StepPlace& place, LineRole role) {
  const std::vector<gt::LineFact> facts = gt::linesAt(spec(), place, role);
  for (std::size_t i = 0; i < facts.size(); ++i) lineRow({place, role, i}, facts[i]);
}

void CardParts::lineAdder(Flow& flow, const char* label, const char* id, const StepPlace& place, LineRole role,
                          const char* tip) {
  flow.nextQuiet(label);
  const std::string popup = std::format("{}_lines", id);
  if (quietButton(label, id, tip)) openList(state(), popup.c_str());
  if (beginList(state(), popup.c_str())) {
    if (const TriggerLane* lane = lineList(std::nullopt, channelsAt(place, role))) {
      edit([place, role, lane](TriggerFile& t, State&) {
        return gt::addLine(t, place, role, gt::Lane{lane->channel, lane->name});
      });
    }
    endList();
  }
}

const gui_text_field::CheckedField& CardParts::typedField(const StepPlace& place, const char* id,
                                                          const std::string& value, const std::string& tip,
                                                          const gui_text_field::CheckedField::Take& take,
                                                          const char* hint) {
  const StepKind kind = gt::kindAt(spec(), place).value_or(StepKind::Edge);
  TriggerViewState::TypedField& typed = state().typed[{place.step, place.part, kind, id}];
  typed.isShown = true;
  typed.field.draw(withId("", id).c_str(), value, errorTextColor(context_.dark), take,
                   ImGuiInputTextFlags_AutoSelectAll, hint);
  if (!ImGui::IsItemActive()) tooltip(tip);
  return typed.field;
}

CardParts::Taken CardParts::takeTime(const StepPlace& place, TimeRole role, std::string_view text) {
  const bool empty = text.find_first_not_of(' ') == std::string_view::npos;
  const bool mayBeEmpty = role == TimeRole::Within || role == TimeRole::NotBefore || role == TimeRole::AllWithin ||
                          role == TimeRole::Setup || role == TimeRole::Hold;
  std::optional<row::Duration> time;
  if (!empty || !mayBeEmpty) {
    const auto parsed = trigger_file::parseDuration(text);
    if (!parsed) return std::unexpected(parsed.error());
    time = *parsed;
  }
  edit([place, role, time](TriggerFile& t, State&) { return gt::setTime(t, place, role, time); });
  return {};
}

const gui_text_field::CheckedField& CardParts::timeField(const StepPlace& place, TimeRole role, const char* hint,
                                                         const char* tip) {
  const auto time = gt::timeAt(spec(), place, role);
  const bool zeroIsShown = role == TimeRole::AllWithin;
  const std::string shown =
    time && (time->picoseconds != 0 || zeroIsShown) ? trigger_file::durationText(*time) : std::string();
  const std::string samples =
    shown.empty() ? std::string() : gt::timeInSamples(spec(), place, role, context_.rateMilliHz, currentTranslator());
  const auto take = [&](std::string_view typed) { return takeTime(place, role, typed); };
  return typedField(place, idOf(role), shown, twoLines(samples, tip), take, hint);
}

bool CardParts::timeIsShown(const StepPlace& place, TimeRole role) const {
  const auto& open = context_.state.openTime;
  return gt::timeAt(spec(), place, role).has_value() || (open && open->place == place && open->role == role);
}

void CardParts::limit(Flow& flow, const char* label, TimeRole role, const char* tip) {
  const StepPlace place{step_};
  if (!timeIsShown(place, role)) return;
  const float inner = ImGui::GetStyle().ItemInnerSpacing.x;
  const float labelWidth = ImGui::CalcTextSize(label).x + inner;
  const float widest = std::round(em() * kLimitFieldEm);
  const float beside = (std::min)(widest, flow.width() - labelWidth - markWidth());
  const bool fits = beside >= em() * kNarrowestLimitFieldEm;
  const float field = fits ? beside : widest;
  flow.next(fits ? labelWidth + field + markWidth() : labelWidth);
  flow.lineHasFrames();
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextLink));
  ImGui::TextUnformatted(label);
  ImGui::PopStyleColor();
  if (fits) {
    ImGui::SameLine(0, inner);
  } else {
    flow.next(flow.width());
  }
  auto& open = state().openTime;
  const bool isOpen = open && open->place == place && open->role == role;
  if (isOpen && !open->focusAsked) {
    ImGui::SetKeyboardFocusHere();
    open->focusAsked = true;
  }
  ImGui::SetNextItemWidth(field);
  const bool isRefused = !timeField(place, role, "5 ms", tip).refusal().empty();
  if (isOpen) {
    if (ImGui::IsItemActive()) {
      open->wasActive = true;
    } else if (open->wasActive && !isRefused) {
      open.reset();
    }
  }
  ImGui::SameLine(0, 0);
  Flow::dropCursor(markDrop());
  if (markButton(std::format("remove_{}", idOf(role)).c_str(), Mark::Cross, tr("Remove limit"))) {
    state().openTime.reset();
    edit([place, role](TriggerFile& t, State&) {
      return gt::setTime(t, place, role, std::nullopt);
    });
  }
}

void CardParts::limitAdder(Flow& flow, const char* label, const StepPlace& place, TimeRole role, const char* tip) {
  if (timeIsShown(place, role)) return;
  flow.nextQuiet(label);
  if (quietButton(label, std::format("add_{}", idOf(role)).c_str(), tip)) {
    state().openTime = TriggerViewState::OpenTime{place, role};
  }
}

void CardParts::kindButton(const StepPlace& place, float left, float right) {
  const StepKind kind = gt::kindAt(spec(), place).value_or(StepKind::Edge);
  const std::string title = gt::kindTitle(kind, currentTranslator());
  const ImGuiStyle& style = ImGui::GetStyle();
  const float pad = quietPadding().x;
  const float arrow = kindArrowWidth();
  const float fullWidth = ImGui::CalcTextSize(title.c_str()).x;
  const float textWidth = (std::min)(fullWidth, right - left - arrow - pad);
  const float height = ImGui::GetFrameHeight();
  ImGui::SetCursorScreenPos(ImVec2(left - pad, ImGui::GetCursorScreenPos().y));
  pushQuietStyle(ImGuiCol_Text);
  if (ImGui::Button(withId("", "kind").c_str(), ImVec2(textWidth + arrow + 2 * pad, height))) {
    openList(state(), "kinds");
  }
  popQuietStyle();
  const std::string purpose = gt::kindPurpose(kind, currentTranslator());
  tooltip(twoLines(textWidth < fullWidth ? title : "", purpose));
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float textTop = min.y + std::floor((height - em()) / 2);
  drawBoldText(ImVec2(left, textTop), title.c_str(), left + textWidth + style.ItemInnerSpacing.x / 2);
  ImGui::RenderArrow(draw, ImVec2(left + textWidth + style.ItemInnerSpacing.x, textTop + em() * 0.2f),
                     ImGui::GetColorU32(ImGuiCol_TextDisabled), ImGuiDir_Down, 0.6f);
  const ImVec2 size = stepDrawingSize();
  if (max.x + gap_ + size.x <= right) {
    const ImU32 line = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    drawStepKind(draw, ImVec2(right - size.x, min.y + std::floor((height - size.y) / 2)), kind,
                 isUpsideDown(spec(), place), {line, ImGui::GetColorU32(ImGuiCol_TextLink)});
  }
  if (beginList(state(), "kinds")) {
    const bool withAnyOf = !place.part;
    if (const auto picked = stepKindList(kind, withAnyOf)) {
      edit([place, picked, decoders = context_.decoders](TriggerFile& t, State& s) {
        if (!gt::setKind(t, place, *picked)) return false;
        readyNewStep(t, s, place, decoders);
        return true;
      });
    }
    endList();
  }
}

void CardParts::widthFields(const StepPlace& place) {
  const row::Width* width = gt::widthAt(spec(), place);
  if (width == nullptr) return;
  const std::array<const char*, 4> texts{tr("shorter than"), tr("longer than"), tr("between"), tr("outside")};
  firstField();
  if (const auto picked = choiceCombo("width_rule", texts, static_cast<int>(width->rule))) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setWidthRule(t, place, static_cast<row::WidthRule>(*picked));
    });
  }
  secondField();
  timeField(place, TimeRole::WidthLow);
  if (gt::timeAt(spec(), place, TimeRole::WidthHigh)) {
    rowLabel(tr("and"));
    secondField();
    timeField(place, TimeRole::WidthHigh);
  }
}

void CardParts::patternFields(const StepPlace& place) {
  lineRows(place, LineRole::Main);
  valueFields(place);
  const auto& step = std::get<row::PatternStep>(*gt::plainAt(spec(), place));
  const std::array<const char*, 5> texts{tr("is there"), tr("begins"), tr("ends"), tr("is there for"), tr("lasted")};
  const bool timed = step.rule == row::PatternRule::Lasts;
  if (timed) {
    firstField();
  } else {
    wholeField();
  }
  if (const auto picked = choiceCombo("pattern_rule", texts, static_cast<int>(step.rule),
                                      tr("When pattern counts: at once, when it begins or ends, after some time, or by "
                                         "how long it lasted"))) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setPatternRule(t, place, static_cast<row::PatternRule>(*picked));
    });
  }
  if (timed) {
    secondField();
    timeField(place, TimeRole::Main);
  }
  if (step.rule == row::PatternRule::Lasted) widthFields(place);
}

void CardParts::numberField(const StepPlace& place, const char* id, bool high) {
  const auto& step = std::get<row::EdgeCountStep>(*gt::plainAt(spec(), place));
  const auto take = [&](std::string_view typed) {
    return gui_capture::parseCount(typed, "number of edges", 0, UINT32_MAX).transform([&](std::uint64_t number) {
      const auto count = static_cast<std::uint32_t>(number);
      const std::uint32_t low = high ? step.low : count;
      const std::uint32_t top = high ? count : step.high;
      edit([place, low, top](TriggerFile& t, State&) { return gt::setCount(t, place, low, top); });
    });
  };
  typedField(place, id, display_text::withThousands(high ? step.high : step.low), {}, take);
}

void CardParts::countFields(const StepPlace& place) {
  const auto& step = std::get<row::EdgeCountStep>(*gt::plainAt(spec(), place));
  lineRows(place, LineRole::Main);
  const std::array<const char*, 5> rules{tr("edge number"), tr("fewer than"), tr("more than"), tr("between"),
                                         tr("outside")};
  firstField();
  if (const auto picked = choiceCombo("count_rule", rules, static_cast<int>(step.rule))) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setCountRule(t, place, static_cast<row::CountRule>(*picked));
    });
  }
  secondField();
  numberField(place, "count_low", false);
  if (step.rule == row::CountRule::Between || step.rule == row::CountRule::Outside) {
    rowLabel(tr("and"));
    secondField();
    numberField(place, "count_high", true);
  }
  const bool firstStep = place.step == 0;
  const std::array<const char*, 4> froms{tr("after pause of"), firstStep ? tr("after start") : tr("after step before"),
                                         tr("between edges of"), tr("in one pulse of")};
  const bool pause = std::holds_alternative<row::AfterPause>(step.counted);
  if (pause) {
    firstField();
  } else {
    wholeField();
  }
  if (const auto picked = choiceCombo("counted_from", froms, static_cast<int>(step.counted.index()),
                                      tr("Where counting of edges begins"))) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setCountedFrom(t, place, static_cast<gt::CountedFrom>(*picked));
    });
  }
  if (pause) {
    secondField();
    timeField(place, TimeRole::Pause, "", tr("Line has no edge for this long before counting begins"));
  }
  lineRows(place, LineRole::Counted);
}

void CardParts::bitPopup(const StepPlace& place) {
  if (!beginList(state(), "bits")) return;
  const std::vector<std::uint32_t> bits = channelsAt(place, LineRole::Bus);
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  quietText(tr("First chosen line is lowest bit"));
  for (const TriggerLane& lane : context_.lanes) {
    if (!lane.captured) continue;
    const auto found = std::ranges::find(bits, lane.channel);
    const bool used = found != bits.end();
    const auto bit = static_cast<std::size_t>(found - bits.begin());
    ImGui::PushID(static_cast<int>(lane.channel));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = em() * 14.0f;
    if (ImGui::Selectable("##line", used, ImGuiSelectableFlags_None, ImVec2(width, 0))) {
      edit([place, used, bit, picked = &lane](TriggerFile& t, State&) {
        return used ? gt::removeLine(t, {place, LineRole::Bus, bit})
                    : gt::addLine(t, place, LineRole::Bus, gt::Lane{picked->channel, picked->name});
      });
    }
    const std::string bitText = used ? trf("bit {}", bit) : std::string();
    const float bitWidth = ImGui::CalcTextSize(bitText.c_str()).x;
    drawChannelChoice(at, channelChipWidth(), lane.channel, lane.name, lane.color, context_.dark,
                      at.x + width - bitWidth - gap_);
    ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + width - bitWidth, at.y),
                                        ImGui::GetColorU32(ImGuiCol_TextDisabled), bitText.c_str());
    ImGui::PopID();
  }
  ImGui::PopItemFlag();
  endList();
}

void CardParts::bitChips(const StepPlace& place, const row::BusValue& value) {
  Flow flow(fieldLeft_, fieldLeft_ + wholeWidth());
  const char* label = tr("value of");
  flow.next(ImGui::CalcTextSize(label).x);
  quietText(label);
  const ImVec2 size(channelChipWidth(), ImGui::GetTextLineHeight());
  for (std::size_t i = value.lines.size(); i-- > 0;) {
    const TriggerLane* lane = laneOf(value.lines[i]);
    if (lane == nullptr) continue;
    ImGui::PushID(static_cast<int>(i));
    flow.next(size.x);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("bit", size, ImGuiButtonFlags_EnableNav)) {
      ImGui::PopID();
      openList(state(), "bits");
      ImGui::PushID(static_cast<int>(i));
    }
    drawChannelChoice(at, size.x, lane->channel, {}, lane->color, context_.dark);
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
      ImGui::SetDragDropPayload(kDraggedBit, &i, sizeof(i));
      ImGui::TextUnformatted(trf("bit {}: {}", i, lane->name).c_str());
      ImGui::EndDragDropSource();
    } else {
      tooltip(trf("bit {}: {}\nDrag to change order, click to choose lines", i, lane->name));
    }
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kDraggedBit)) {
        std::size_t from = 0;
        std::memcpy(&from, payload->Data, sizeof(from));
        edit([place, from, i](TriggerFile& t, State&) {
          return gt::moveLine(t, {place, LineRole::Bus, from}, i);
        });
      }
      ImGui::EndDragDropTarget();
    }
    ImGui::PopID();
  }
  const char* add = tr("+ bit");
  flow.lineIsText();
  flow.nextQuiet(add);
  if (quietButton(add, "add_bit", tr("Chooses lines of value, lowest bit first"))) openList(state(), "bits");
}

void CardParts::valueFields(const StepPlace& place) {
  const row::BusValue* value = valueAt(spec(), place);
  if (value == nullptr) return;
  bitChips(place, *value);
  const auto& remembered = state().pickedValueRule;
  const gt::ValueChoice choice = remembered && remembered->place == place
                                   ? trigger_sentence::valueChoiceAs(*value, remembered->rule)
                                   : trigger_sentence::valueChoice(*value);
  const std::array<const char*, 6> texts{tr("is"),       tr("is not"),   tr("is from"),
                                         tr("is not from"), tr("is below"), tr("is above")};
  const auto remember = [place](State& s, ValueRule rule) {
    s.pickedValueRule = TriggerViewState::PickedValueRule{place, rule};
  };
  firstField();
  if (const auto picked = choiceCombo("value_rule", texts, static_cast<int>(choice.rule))) {
    const auto rule = static_cast<ValueRule>(*picked);
    edit([place, rule, remember](TriggerFile& t, State& s) {
      remember(s, rule);
      return gt::setValueRule(t, place, rule);
    });
  }
  if (columns_.stacked) {
    removeAtEnd("remove_value", tr("Remove value"), [place](TriggerFile& t, State&) {
      return gt::removeValue(t, place);
    });
  }
  const auto number = [&](const char* id, bool second) {
    const auto take = [&](std::string_view typed) -> Taken {
      const auto parsed = trigger_sentence::parseValue(typed);
      if (!parsed) return std::unexpected(parsed.error());
      gt::ValueChoice wanted = choice;
      (second ? wanted.second : wanted.first) = *parsed;
      if (choice.rule == ValueRule::Below && *parsed == 0) return std::unexpected(tr("no value is below 0"));
      if (choice.rule == ValueRule::Above && *parsed == UINT32_MAX) {
        return std::unexpected(trf("no value is above {}", display_text::withThousands(UINT32_MAX)));
      }
      edit([place, wanted, remember](TriggerFile& t, State& s) {
        remember(s, wanted.rule);
        return gt::setValue(t, place, wanted);
      });
      return {};
    };
    typedField(place, id, trigger_sentence::valueText(second ? choice.second : choice.first),
               tr("Decimal, hex or binary number: 63, 0x3F, 0b111111"), take);
  };
  secondField();
  number("value_first", false);
  if (!columns_.stacked) {
    removeAtEnd("remove_value", tr("Remove value"), [place](TriggerFile& t, State&) {
      return gt::removeValue(t, place);
    });
  }
  if (choice.rule == ValueRule::FromTo || choice.rule == ValueRule::NotFromTo) {
    rowLabel(tr("to"));
    secondField();
    number("value_second", true);
  }
}

void CardParts::readFields(const StepPlace& place) {
  const auto& step = std::get<row::EdgeStep>(*gt::plainAt(spec(), place));
  const bool reads = !step.other.levels.empty() || step.other.value;
  if (step.readAtPicoseconds == 0 && !(reads && moreIsOpen())) return;
  const std::array<const char*, 3> texts{tr("read at edge"), tr("read after edge"), tr("read before edge")};
  const int side = step.readAtPicoseconds == 0 ? 0 : step.readAtPicoseconds > 0 ? 1 : 2;
  if (side == 0) {
    wholeField();
  } else {
    firstField();
  }
  if (const auto picked = choiceCombo("read_side", texts, side, tr("When levels and value of other lines are read"))) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setReadSide(t, place, static_cast<gt::ReadSide>(*picked));
    });
  }
  if (side != 0) {
    secondField();
    timeField(place, TimeRole::Read);
  }
}

void CardParts::plainFields(const StepPlace& place) {
  switch (gt::kindAt(spec(), place).value_or(StepKind::Edge)) {
    case StepKind::Edge: {
      lineRows(place, LineRole::Main);
      const auto& step = std::get<row::EdgeStep>(*gt::plainAt(spec(), place));
      if (step.allWithin || (moreIsOpen() && step.edges.size() > 1)) {
        rowLabel(tr("all within"), tr("Empty: any one of edges is enough. Time: all of them, at most this far apart"));
        secondField();
        timeField(place, TimeRole::AllWithin, tr("any one"));
      }
      if (!step.other.levels.empty()) caption(tr("with"));
      lineRows(place, LineRole::AtEdge);
      valueFields(place);
      readFields(place);
      break;
    }
    case StepKind::Pulse:
    case StepKind::Interval:
      lineRows(place, LineRole::Main);
      widthFields(place);
      break;
    case StepKind::Quiet:
      lineRows(place, LineRole::Main);
      rowLabel(tr("no edge for"));
      secondField();
      timeField(place, TimeRole::Main);
      break;
    case StepKind::Pattern:
      patternFields(place);
      break;
    case StepKind::EdgeCount:
      countFields(place);
      break;
    case StepKind::SetupHold:
      caption(tr("clock"));
      lineRows(place, LineRole::Main);
      caption(tr("data"));
      lineRows(place, LineRole::Data);
      rowLabel(tr("setup"), tr("Found when data changes less than this before clock edge"));
      secondField();
      timeField(place, TimeRole::Setup, tr("not checked"));
      rowLabel(tr("hold"), tr("Found when data changes less than this after clock edge"));
      secondField();
      timeField(place, TimeRole::Hold, tr("not checked"));
      break;
    case StepKind::Wait:
      rowLabel(tr("time"));
      secondField();
      timeField(place, TimeRole::Main, "1 ms");
      break;
    case StepKind::Decoded:
      decodedFields(place);
      break;
    case StepKind::AnyOf:
      break;
  }
}

void CardParts::decodedFields(const StepPlace& place) {
  const auto& step = std::get<row::DecodedStep>(*gt::plainAt(spec(), place));
  if (step.decoder == row::kNoDecoder && context_.decoders.empty() && spec().decoders.empty()) {
    wholeField();
    if (ImGui::Button(withId(tr("Add decoder..."), "add_decoder").c_str(), ImVec2(wholeWidth(), 0))) {
      context_.addDecoder = place;
    }
    tooltip(tr("Opens Decoders view: choose decoder and its channels there"));
  } else {
    firstField();
    decoderCombo(place);
    secondField();
    decodedRowCombo(place, step);
  }
  if (std::holds_alternative<trigger_items::AskedNumber>(step.items.wanted)) {
    askedNumberFields(place, step);
  } else {
    itemsField(place, step);
  }
  beginningFields(place, step);
}

void CardParts::decoderCombo(const StepPlace& place) {
  const std::vector<gt::DecoderChoice> choices = gt::decoderChoices(
    spec(), place, state().decoderLinks, context_.decoders, state().words.words().vocabularies, currentTranslator());
  const auto current = std::ranges::find(choices, true, &gt::DecoderChoice::current);
  const float width = ImGui::CalcItemWidth();
  if (ImGui::BeginCombo(withId("", "decoder").c_str(), "", ImGuiComboFlags_HeightLarge)) {
    decoderList(place, choices);
    ImGui::EndCombo();
  } else if (current == choices.end()) {
    tooltip(tr("Decoder whose items are waited for"));
  } else {
    const std::string note = current->note.empty() ? std::string() : std::format(", {}", current->note);
    const std::string name = current->text + note;
    tooltip(twoLines(name, current->tip));
  }
  const float right = ImGui::GetItemRectMin().x + width - ImGui::GetFrameHeight();
  if (!ImGui::BeginComboPreview()) return;
  const char* shown = current == choices.end() ? tr("Choose decoder") : current->text.c_str();
  if (current == choices.end()) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(right, at.y + em()), right, shown, nullptr, nullptr);
  if (current == choices.end()) ImGui::PopStyleColor();
  ImGui::EndComboPreview();
}

void CardParts::decoderList(const StepPlace& place, const std::vector<gt::DecoderChoice>& choices) {
  const char* add = tr("Add decoder...");
  const float gap = em();
  float widest = ImGui::CalcTextSize(add).x;
  for (const gt::DecoderChoice& choice : choices) {
    const float note = choice.note.empty() ? 0.0f : gap + ImGui::CalcTextSize(choice.note.c_str()).x;
    widest = (std::max)(widest, ImGui::CalcTextSize(choice.text.c_str()).x + note);
  }
  for (std::size_t i = 0; i < choices.size(); ++i) {
    const gt::DecoderChoice& choice = choices[i];
    ImGui::PushID(static_cast<int>(i));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool picked = ImGui::Selectable("##decoder", choice.current, ImGuiSelectableFlags_None, ImVec2(widest, 0));
    if (picked && !choice.current) {
      if (choice.ofSession) {
        edit([place, session = context_.decoders, decoder = *choice.ofSession](TriggerFile& t, State& s) {
          return gt::takeDecoder(t, place, session, decoder, s.decoderLinks);
        });
      } else {
        const trigger_items::Vocabulary* words = state().words.words().of(choice.kept);
        const std::vector<std::string> rows = words != nullptr ? gt::rowsOf(*words) : std::vector<std::string>{};
        edit([place, kept = choice.kept, rows](TriggerFile& t, State&) {
          return gt::useDecoder(t, place, kept, rows);
        });
      }
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), choice.text.c_str());
    if (!choice.note.empty()) {
      const ImVec2 beside(at.x + widest - ImGui::CalcTextSize(choice.note.c_str()).x, at.y);
      draw->AddText(beside, ImGui::GetColorU32(ImGuiCol_TextDisabled), choice.note.c_str());
    }
    tooltip(choice.tip);
    if (choice.current) ImGui::SetItemDefaultFocus();
    ImGui::PopID();
  }
  if (!choices.empty()) ImGui::Separator();
  if (ImGui::Selectable(withId(add, "add_decoder").c_str())) context_.addDecoder = place;
}

void CardParts::decodedRowCombo(const StepPlace& place, const row::DecodedStep& step) {
  const trigger_items::Vocabulary* words = state().words.words().of(step.decoder);
  const std::vector<std::string> rows = words != nullptr ? gt::rowsOf(*words) : std::vector<std::string>{};
  const auto isCurrent = [&](const std::string& row) { return trigger_items::sameName(row, step.items.row); };
  const auto current = std::ranges::find_if(rows, isCurrent);
  const std::string shown = current != rows.end() ? *current : trigger_file::shownText(step.items.row);
  const float width = ImGui::CalcItemWidth();
  ImGui::BeginDisabled(rows.empty());
  if (ImGui::BeginCombo(withId("", "row").c_str(), "", ImGuiComboFlags_HeightLarge)) {
    for (std::size_t i = 0; i < rows.size(); ++i) {
      ImGui::PushID(static_cast<int>(i));
      const bool selected = isCurrent(rows[i]);
      if (ImGui::Selectable(withId(rows[i].c_str(), "choice").c_str(), selected) && !selected) {
        edit([place, name = rows[i]](TriggerFile& t, State&) { return gt::setDecodedRow(t, place, name); });
      }
      if (selected) ImGui::SetItemDefaultFocus();
      ImGui::PopID();
    }
    ImGui::EndCombo();
  } else {
    tooltip(twoLines(shown, tr("Row of decoder, as its lane shows it")));
  }
  const float right = ImGui::GetItemRectMin().x + width - ImGui::GetFrameHeight();
  if (ImGui::BeginComboPreview()) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const char* text = shown.empty() ? tr("Row") : shown.c_str();
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(right, at.y + em()), right, text, nullptr,
                              nullptr);
    ImGui::EndComboPreview();
  }
  ImGui::EndDisabled();
}

void CardParts::markMistake(const std::string& text, const trigger_items::Mistake& mistake) {
  if (mistake.length == 0 || mistake.at + mistake.length > text.size()) return;
  const ImVec2 pad = ImGui::GetStyle().FramePadding;
  const ImVec2 min(ImGui::GetItemRectMin().x + pad.x, ImGui::GetItemRectMin().y);
  const ImVec2 max(ImGui::GetItemRectMax().x - pad.x, ImGui::GetItemRectMax().y);
  const ImGuiInputTextState* typed = ImGui::GetInputTextState(ImGui::GetItemID());
  const float scrolled = typed != nullptr && ImGui::IsItemActive() ? typed->Scroll.x : 0.0f;
  const char* const from = text.data() + mistake.at;
  const float left = min.x - scrolled + ImGui::CalcTextSize(text.data(), from).x;
  const float right = left + ImGui::CalcTextSize(from, from + mistake.length).x;
  const float thick = (std::max)(2.0f, std::round(2.0f * em() / kFontSizeBase));
  const float bottom = (std::min)(min.y + pad.y + em() + thick, max.y);
  const ImVec4 color = errorTextColor(context_.dark);
  ImVec4 tint = color;
  tint.w = 0.18f;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->PushClipRect(min, max, true);
  draw->AddRectFilled(ImVec2(left, min.y + pad.y), ImVec2(right, bottom), ImGui::GetColorU32(tint));
  draw->AddRectFilled(ImVec2(left, bottom - thick), ImVec2(right, bottom), ImGui::GetColorU32(color));
  draw->PopClipRect();
}

void CardParts::itemChips(const std::vector<gt::ItemChip>& chips) {
  const float gap = std::round(em() * 0.25f);
  const float height = std::round(em() * 1.35f);
  const float room = wholeWidth();
  const auto widthOf = [&](const gt::ItemChip& chip) {
    return (std::min)(room, (std::max)(em() * 1.6f, ImGui::CalcTextSize(chip.text.c_str()).x + em() * 0.7f));
  };
  const std::vector<gt::ItemChip> shown =
    gt::foldedChips(chips, room * kMostChipLines, [&](const gt::ItemChip& chip) { return widthOf(chip) + gap; });
  goToLeft();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImVec2 next = at;
  std::string report;
  for (const gt::ItemChip& chip : shown) {
    const float width = widthOf(chip);
    if (next.x > at.x && next.x + width > at.x + room) next = ImVec2(at.x, next.y + height + gap);
    drawItemBox(next, ImVec2(next.x + width, next.y + height), chip.text, chip.any ? ItemLook::Any : ItemLook::Asked,
                context_.dark);
    next.x += width + gap;
    report += chip.any ? std::format("({})", chip.text) : std::format("[{}]", chip.text);
  }
  ImGui::Dummy(ImVec2(room, next.y + height - at.y));
  noteItems(report);
}

void CardParts::itemsField(const StepPlace& place, const row::DecodedStep& step) {
  constexpr std::size_t kMostBytes = trigger_items::kMostAskedCharacters * 4 + 1;
  std::array<char, kMostBytes> buffer{};
  std::snprintf(buffer.data(), buffer.size(), "%s", gt::itemsLine(step.items).c_str());
  wholeField();
  if (state().itemsToType == place) {
    ImGui::SetKeyboardFocusHere();
    state().itemsToType.reset();
  }
  const gui_text_field::Commit commit = gui_text_field::committedInputText(
    withId("", "items").c_str(), buffer.data(), buffer.size(), ImGuiInputTextFlags_None, "9F ?? ??");
  const bool active = ImGui::IsItemActive();
  const std::string text(buffer.data());
  if (commit != gui_text_field::Commit::None) {
    edit([place, text](TriggerFile& t, State&) { return gt::setAskedItems(t, place, text); });
  }
  const trigger_items::Vocabulary* words = state().words.words().of(step.decoder);
  if (words == nullptr) return;
  if (!active) tooltip(gt::itemsHelp(*words, step.items.row, currentTranslator()));
  const float width = wholeWidth();
  if (active && text.find_first_not_of(" ,") == std::string::npos) {
    goToLeft();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextUnformatted(tr("As lane shows them: 9F, ?? for any, not 00, 10 to 1F"));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    return;
  }
  const gt::ItemsRead read = gt::readItems(text, *words, step.items.row, currentTranslator());
  if (!read.mistake) {
    itemChips(read.chips);
    return;
  }
  markMistake(text, *read.mistake);
  goToLeft();
  errorText(read.mistake->message, context_.dark, width);
  noteItems(std::format("{}+{}: {}", read.mistake->at, read.mistake->length, read.mistake->message));
}

void CardParts::numberLimit(const StepPlace& place, const trigger_items::AskedNumber& asked, bool second) {
  const gt::NumberChoice choice = gt::numberChoice(asked.limits);
  const auto take = [&](std::string_view typed) {
    return gt::parseNumber(typed).transform([&](std::int64_t number) {
      gt::NumberChoice wanted = choice;
      (second ? wanted.second : wanted.first) = number;
      edit([place, asked, wanted](TriggerFile& t, State&) {
        return gt::setAskedNumber(t, place, {gt::withChoice(asked.limits, wanted), asked.kind});
      });
    });
  };
  typedField(place, second ? "number_second" : "number_first",
             trigger_items::numberText(second ? choice.second : choice.first),
             tr("Decimal, hex or binary number: 100'000, -5, 0x3F"), take);
}

void CardParts::askedNumberFields(const StepPlace& place, const row::DecodedStep& step) {
  const auto& asked = std::get<trigger_items::AskedNumber>(step.items.wanted);
  const auto change = [&](const trigger_items::AskedNumber& wanted) {
    edit([place, wanted](TriggerFile& t, State&) { return gt::setAskedNumber(t, place, wanted); });
  };
  const auto remove = [&] {
    removeAtEnd("remove_number", tr("Compare items instead of number"), [place](TriggerFile& t, State&) {
      return gt::askForItems(t, place);
    });
  };
  const std::array<const char*, 4> counts{tr("1 item"), tr("2 items"), tr("3 items"), tr("4 items")};
  rowLabel(tr("number of"), tr("Items that follow each other are read as one number"));
  if (columns_.stacked) remove();
  secondField();
  const int items = std::clamp(static_cast<int>(asked.limits.items), 1, 4) - 1;
  if (const auto picked = choiceCombo("number_items", counts, items)) {
    trigger_items::AskedNumber wanted = asked;
    wanted.limits.items = static_cast<std::uint32_t>(*picked) + 1;
    change(wanted);
  }
  if (!columns_.stacked) remove();
  const std::array<const char*, 6> rules{tr("is"),          tr("is not"),   tr("is from"),
                                         tr("is not from"), tr("is below"), tr("is above")};
  const gt::NumberChoice choice = gt::numberChoice(asked.limits);
  firstField();
  if (const auto picked = choiceCombo("number_rule", rules, static_cast<int>(choice.rule))) {
    change({gt::withRule(asked.limits, static_cast<ValueRule>(*picked)), asked.kind});
  }
  secondField();
  numberLimit(place, asked, false);
  if (choice.rule == ValueRule::FromTo || choice.rule == ValueRule::NotFromTo) {
    rowLabel(tr("to"));
    secondField();
    numberLimit(place, asked, true);
  }
  const std::array<const char*, 2> signs{tr("unsigned"), tr("signed")};
  firstField();
  if (const auto picked = choiceCombo("number_sign", signs, asked.limits.isSigned ? 1 : 0)) {
    trigger_items::AskedNumber wanted = asked;
    wanted.limits.isSigned = *picked == 1;
    change(wanted);
  }
  if (asked.limits.items > 1) {
    const std::array<const char*, 2> orders{tr("high first"), tr("low first")};
    secondField();
    if (const auto picked = choiceCombo("number_order", orders, asked.limits.highFirst ? 0 : 1,
                                        tr("Whether first item has highest or lowest digits"))) {
      trigger_items::AskedNumber wanted = asked;
      wanted.limits.highFirst = *picked == 0;
      change(wanted);
    }
  }
  const trigger_items::Vocabulary* words = state().words.words().of(step.decoder);
  if (words == nullptr) return;
  const std::vector<std::string> kinds = gt::kindsWithValue(*words, step.items.row);
  if (kinds.size() > 1 || !asked.kind.empty()) {
    wholeField();
    const std::string shown = asked.kind.empty() ? tr("any item with value") : trigger_file::shownText(asked.kind);
    if (ImGui::BeginCombo(withId("", "number_kind").c_str(), shown.c_str())) {
      for (std::size_t i = 0; i <= kinds.size(); ++i) {
        const std::string kind = i == 0 ? std::string() : kinds[i - 1];
        ImGui::PushID(static_cast<int>(i));
        const std::string label = withId(i == 0 ? tr("any item with value") : kind.c_str(), "choice");
        if (ImGui::Selectable(label.c_str(), kind == asked.kind) && kind != asked.kind) change({asked.limits, kind});
        ImGui::PopID();
      }
      ImGui::EndCombo();
    } else {
      tooltip(tr("Which items make number"));
    }
  }
  const bool rowIsKnown = trigger_items::rowNamed(*words, step.items.row).has_value();
  const std::string problem = rowIsKnown ? gt::askedProblem(step.items, *words) : std::string();
  noteItems(problem);
  if (problem.empty()) return;
  goToLeft();
  errorText(problem, context_.dark, wholeWidth());
}

void CardParts::beginningNumber(const StepPlace& place, const char* id, std::uint64_t shown, std::uint64_t most,
                                bool every) {
  const auto take = [&](std::string_view typed) {
    return gui_capture::parseCount(typed, every ? "number of items" : "item number", 1, most)
      .transform([&](std::uint64_t count) {
        edit([place, every, count](TriggerFile& t, State&) {
          return every ? gt::setEvery(t, place, count) : gt::setItemNumber(t, place, count);
        });
      });
  };
  typedField(place, id, display_text::withThousands(shown), {}, take);
}

void CardParts::beginningFields(const StepPlace& place, const row::DecodedStep& step) {
  const gt::Beginning beginning = gt::beginningOf(step.items);
  const bool numbered = beginning == gt::Beginning::ItemNumber || beginning == gt::Beginning::EveryItems;
  const std::array<const char*, 4> texts{tr("at any item"), tr("at first item"), tr("at item number"),
                                         tr("repeating from item")};
  const char* tip = step_ == 0 ? tr("Where these items may begin, counted from start")
                               : tr("Where these items may begin, counted from step before");
  if (numbered) {
    firstField();
  } else {
    wholeField();
  }
  if (const auto picked = choiceCombo("beginning", texts, static_cast<int>(beginning), tip)) {
    edit([place, picked](TriggerFile& t, State&) {
      return gt::setBeginning(t, place, static_cast<gt::Beginning>(*picked));
    });
  }
  if (!numbered) return;
  constexpr bool every = true;
  secondField();
  beginningNumber(place, "item_number", step.items.number, trigger_items::kMostItemNumber, !every);
  if (beginning != gt::Beginning::EveryItems) return;
  rowLabel(tr("items apart"));
  secondField();
  beginningNumber(place, "every", step.items.every, trigger_items::kMostEvery, every);
}

bool CardParts::hasMore(const StepPlace& place) const {
  if (const auto* any = std::get_if<row::AnyOfStep>(&spec().steps[place.step].kind); any != nullptr && !place.part) {
    for (std::size_t part = 0; part < any->parts.size(); ++part) {
      if (hasMore({place.step, part})) return true;
    }
  }
  if (place.step == 0 && !place.part) return true;
  const auto kind = gt::kindAt(spec(), place);
  return kind == StepKind::Edge || kind == StepKind::Decoded;
}

void CardParts::adders(Flow& flow, const StepPlace& place) {
  const auto kind = gt::kindAt(spec(), place);
  if (kind == StepKind::Edge) {
    lineAdder(flow, tr("+ line"), "add_main", place, LineRole::Main, tr("Edge on any one of lines is enough"));
    lineAdder(flow, tr("+ with"), "add_with", place, LineRole::AtEdge, tr("Other line must be low or high at edge"));
  }
  if (kind == StepKind::Quiet) {
    lineAdder(flow, tr("+ line"), "add_main", place, LineRole::Main, tr("None of lines may have edge"));
  }
  if (kind == StepKind::Pattern) {
    lineAdder(flow, tr("+ line"), "add_main", place, LineRole::Main, tr("One more line that must be low or high"));
  }
  if (kind == StepKind::SetupHold) {
    lineAdder(flow, tr("+ data"), "add_data", place, LineRole::Data, tr("One more data line"));
  }
  if (kind == StepKind::Decoded && moreIsOpen()) {
    const auto& asked = std::get<row::DecodedStep>(*gt::plainAt(spec(), place)).items;
    const char* label = tr("+ number");
    if (std::holds_alternative<std::vector<std::string>>(asked.wanted)) {
      flow.nextQuiet(label);
      if (quietButton(label, "add_number", tr("Compares number made of 1 to 4 items with limits"))) {
        edit([place](TriggerFile& t, State&) { return gt::askForNumber(t, place); });
      }
    }
  }
  const bool mayHaveValue = kind == StepKind::Pattern || (kind == StepKind::Edge && moreIsOpen());
  if (mayHaveValue && valueAt(spec(), place) == nullptr) {
    const char* label = tr("+ value");
    flow.nextQuiet(label);
    if (quietButton(label, "add_value", tr("Several lines read as one number"))) openList(state(), "bits");
  }
}

void CardParts::problems() {
  const float width = cardRight_ - gap_ - textLeft_;
  const auto left = [&] { ImGui::SetCursorScreenPos(ImVec2(textLeft_, ImGui::GetCursorScreenPos().y)); };
  for (const auto& [id, typed] : state().typed) {
    if (id.step != step_ || !typed.isShown || typed.field.refusal().empty()) continue;
    left();
    errorText(trf("Not changed: {}", typed.field.refusal()), context_.dark, width);
  }
  const auto& problems = state().texts.problems();
  if (step_ >= problems.size() || !problems[step_]) return;
  const gt::TriggerProblem& problem = *problems[step_];
  if (problem.atItems) return;
  left();
  errorText(problem.text, context_.dark, width);
  if (!problem.channelToAdd) return;
  left();
  const std::string label = trf("Capture channel {}", *problem.channelToAdd);
  if (ImGui::SmallButton(withId(label.c_str(), "capture_channel").c_str())) {
    context_.channelToCapture = problem.channelToAdd;
  }
}

void CardParts::bottomRow() {
  Flow flow(fieldLeft_, cardRight_ - gap_);
  const StepPlace whole{step_};
  const bool anyOf = gt::kindAt(spec(), whole) == StepKind::AnyOf;
  adders(flow, whole);
  if (anyOf && std::get<row::AnyOfStep>(spec().steps[step_].kind).parts.size() < row::kMostParts) {
    const char* label = tr("+ condition");
    flow.nextQuiet(label);
    if (quietButton(label, "add_part", tr("Adds condition; whichever comes first counts"))) openList(state(), "parts");
    if (beginList(state(), "parts")) {
      constexpr bool withAnyOf = false;
      if (const auto kind = stepKindList(std::nullopt, withAnyOf)) {
        const std::size_t part = std::get<row::AnyOfStep>(spec().steps[step_].kind).parts.size();
        edit([step = step_, part, kind, decoders = context_.decoders](TriggerFile& t, State& s) {
          if (!gt::addPart(t, step, *kind)) return false;
          readyNewStep(t, s, {step, part}, decoders);
          return true;
        });
      }
      endList();
    }
  }
  lineAdder(flow, tr("+ while"), "add_while", whole, LineRole::While,
            tr("Line must stay low or high from step before until this step is over"));
  lineAdder(flow, tr("+ without"), "add_without", whole, LineRole::Without,
            tr("Line must have no edge from step before until this step is over"));
  const bool open = moreIsOpen();
  if (open && step_ == 0) {
    limitAdder(flow, tr("+ not before"), whole, TimeRole::NotBefore, tr("Shortest time after start"));
    limitAdder(flow, tr("+ within"), whole, TimeRole::Within, tr("Longest time after start"));
  }
  if (hasMore(whole)) {
    const char* label = open ? tr("less") : tr("more");
    flow.nextQuiet(label);
    const char* tip = open ? tr("Hides settings that are not used") : tr("Shows settings that few triggers need");
    if (quietButton(label, "more", tip)) {
      state().marks.toggleMore(step_);
    }
  }
  if (marksFitBesideKind(cardLeft_ + kindLeft())) return;
  flow.nextAtRight(marksWidth());
  marks();
}

bool CardParts::marksFitBesideKind(float kindLeft) const {
  float widest = 0.0f;
  for (const StepKind kind : gt::kStepKinds) {
    widest = (std::max)(widest, ImGui::CalcTextSize(gt::kindTitle(kind, currentTranslator())).x);
  }
  return kindLeft + widest + kindArrowWidth() + gap_ + marksWidth() <= cardRight_ - gap_;
}

void CardParts::marks() {
  const std::size_t steps = spec().steps.size();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const auto place = [&](int index) {
    if (index > 0) ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(at.x + static_cast<float>(index) * markWidth(), at.y));
  };
  const auto move = [&](std::size_t to) {
    edit([from = step_, to](TriggerFile& t, State& s) { return moveTriggerStep(t, s, from, to); });
  };
  int index = 0;
  if (steps > 1) {
    place(index++);
    ImGui::BeginDisabled(step_ == 0);
    if (markButton("up", Mark::Up, tr("Earlier (Ctrl+Up)"))) move(step_ - 1);
    ImGui::EndDisabled();
    place(index++);
    ImGui::BeginDisabled(step_ + 1 == steps);
    if (markButton("down", Mark::Down, tr("Later (Ctrl+Down)"))) move(step_ + 1);
    ImGui::EndDisabled();
  }
  place(index);
  if (markButton("remove", Mark::Cross, tr("Remove step (Delete)"))) {
    edit([step = step_](TriggerFile& t, State& s) { return removeTriggerStep(t, s, step); });
  }
}

void CardParts::countLine() {
  const std::string& text = context_.counts[step_];
  goToLeft();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const ImVec2 size = ImGui::CalcTextSize(text.c_str());
  const bool waits = context_.waitsAt == step_;
  ImGui::SetCursorScreenPos(ImVec2(cardLeft_ + gap_, at.y));
  ImGui::Dummy(ImVec2(at.x + size.x - cardLeft_ - gap_, size.y));
  if (waits) tooltip(tr("Trigger waits here"));
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddText(at, textColorNeverDimmed(), text.c_str());
  if (!waits) return;
  const ImVec2 middle(cardLeft_ + std::round(em() * 1.2f), at.y + std::round(size.y / 2));
  draw->AddCircleFilled(middle, std::round(em() * 0.3f),
                        ImGui::ColorConvertFloat4ToU32(triggerPointColor(context_.dark)));
}

void CardParts::card() {
  const ImGuiStyle& style = ImGui::GetStyle();
  gap_ = style.ItemSpacing.x;
  const float width = ImGui::GetContentRegionAvail().x;
  columns_ = gt::cardColumns(width, em(), gap_);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  cardLeft_ = at.x;
  cardRight_ = at.x + width;
  fieldLeft_ = at.x + columns_.left;
  textLeft_ = fieldLeft_;
  const float pad = std::round(em() * 0.4f);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->ChannelsSplit(2);
  draw->ChannelsSetCurrent(1);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, std::round(em() * 0.27f)));
  ImGui::BeginGroup();
  ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + pad));

  const float rowHeight = ImGui::GetFrameHeight();
  const ImVec2 middle(at.x + std::round(em() * 1.2f), at.y + pad + std::round(rowHeight / 2));
  draw->AddCircleFilled(middle, em() * 0.73f, ImGui::GetColorU32(ImGuiCol_CheckMark));
  const std::string number = std::to_string(step_ + 1);
  const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
  draw->AddText(ImVec2(std::round(middle.x - numberSize.x / 2), std::round(middle.y - numberSize.y / 2)),
                ImGui::GetColorU32(ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)), number.c_str());

  const StepPlace whole{step_};
  if (marksFitBesideKind(at.x + kindLeft())) {
    kindButton(whole, at.x + kindLeft(), cardRight_ - 2 * gap_ - marksWidth());
    ImGui::SameLine(0, 0);
    ImGui::SetCursorScreenPos(ImVec2(cardRight_ - gap_ - marksWidth(), ImGui::GetCursorScreenPos().y + markDrop()));
    marks();
  } else {
    kindButton(whole, at.x + kindLeft(), cardRight_ - gap_);
  }
  if (step_ < context_.counts.size()) countLine();
  if (const auto* any = std::get_if<row::AnyOfStep>(&spec().steps[step_].kind)) {
    for (std::size_t part = 0; part < any->parts.size(); ++part) {
      const StepPlace place{step_, part};
      ImGui::PushID(std::format("part{}", part).c_str());
      if (part > 0) {
        goToLeft();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextLink));
        ImGui::TextUnformatted(tr("or"));
        ImGui::PopStyleColor();
      }
      const bool canGo = any->parts.size() > 1;
      kindButton(place, fieldLeft_, fieldLeft_ + wholeWidth());
      if (canGo) {
        removeAtEnd("remove_part", tr("Remove condition"), [place](TriggerFile& t, State& s) {
          forgetTriggerFields(s);
          return gt::removePart(t, place.step, *place.part);
        });
      }
      plainFields(place);
      Flow flow(fieldLeft_, cardRight_ - gap_);
      adders(flow, place);
      bitPopup(place);
      ImGui::PopID();
    }
  } else {
    plainFields(whole);
  }
  if (step_ == 0) {
    Flow flow(fieldLeft_, cardRight_ - gap_);
    limit(flow, tr("not before"), TimeRole::NotBefore, tr("Shortest time after start"));
    limit(flow, tr("within"), TimeRole::Within, tr("Longest time after start"));
  }
  if (!spec().steps[step_].during.empty()) caption(tr("while"));
  lineRows(whole, LineRole::While);
  if (!spec().steps[step_].without.empty()) caption(tr("without"));
  lineRows(whole, LineRole::Without);
  problems();
  bottomRow();
  bitPopup(whole);

  ImGui::SetCursorScreenPos(ImVec2(at.x, ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y + pad));
  ImGui::Dummy(ImVec2(width, 0));
  ImGui::EndGroup();
  ImGui::PopStyleVar();
  const ImVec2 max(cardRight_, ImGui::GetItemRectMax().y);
  const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered() &&
                       ImGui::IsMouseHoveringRect(at, max);
  if (clicked || ImGui::IsItemActive() || keyboardCameTo(ImRect(at, max))) state().marks.select(step_);
  const bool selected = state().marks.selected() == step_;
  draw->ChannelsSetCurrent(0);
  draw->AddRectFilled(at, max, ImGui::GetColorU32(ImGuiCol_PopupBg), style.ChildRounding);
  addEdgeCentredOutline(draw, at, max, ImGui::GetColorU32(selected ? ImGuiCol_CheckMark : ImGuiCol_Border),
                        style.ChildRounding, (std::max)(1.0f, std::round(em() / kFontSizeBase)));
  draw->ChannelsMerge();
  if (state().marks.takeShow(step_)) ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
}

void CardParts::connector() {
  gap_ = ImGui::GetStyle().ItemSpacing.x;
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float right = at.x + ImGui::GetContentRegionAvail().x;
  columns_ = gt::cardColumns(right - at.x, em(), gap_);
  const StepPlace whole{step_};
  Flow flow(at.x + columns_.left, right);
  const bool limited = timeIsShown(whole, TimeRole::NotBefore) || timeIsShown(whole, TimeRole::Within);
  const char* then = limited ? tr("then,") : tr("then");
  flow.next(ImGui::CalcTextSize(then).x);
  if (limited) {
    flow.lineHasFrames();
    ImGui::AlignTextToFramePadding();
  }
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextLink));
  ImGui::TextUnformatted(then);
  ImGui::PopStyleColor();
  limit(flow, tr("not before"), TimeRole::NotBefore, tr("Shortest time after step before"));
  limit(flow, tr("within"), TimeRole::Within, tr("Longest time after step before"));
  if (!limited) flow.lineIsText();
  limitAdder(flow, tr("+ within"), whole, TimeRole::Within, tr("Longest time after step before"));
  limitAdder(flow, tr("+ not before"), whole, TimeRole::NotBefore, tr("Shortest time after step before"));
}

}

void forgetTriggerFields(TriggerViewState& state) {
  state.pickedValueRule.reset();
  state.openTime.reset();
  state.typed.clear();
}

void forgetHiddenTriggerFields(TriggerViewState& state) {
  std::erase_if(state.typed, [](const auto& typed) { return !typed.second.isShown; });
  for (auto& [id, typed] : state.typed) typed.isShown = false;
}

const TriggerLane* channelList(std::span<const TriggerLane> lanes, std::optional<std::uint32_t> current,
                               std::span<const std::uint32_t> taken, bool dark) {
  const float beside = channelChipWidth() + ImGui::GetStyle().ItemInnerSpacing.x;
  float widest = em() * 6.0f;
  bool any = false;
  for (const TriggerLane& lane : lanes) {
    if (!lane.captured) continue;
    any = true;
    widest = (std::max)(widest, beside + ImGui::CalcTextSize(lane.name.c_str()).x);
  }
  if (!any) quietText(tr("No channel is captured"));
  widest = (std::min)(widest, em() * kWidestNameEm);
  const TriggerLane* picked = nullptr;
  for (const TriggerLane& lane : lanes) {
    if (!lane.captured) continue;
    const bool isCurrent = lane.channel == current;
    const bool isTaken = !isCurrent && std::ranges::find(taken, lane.channel) != taken.end();
    ImGui::PushID(static_cast<int>(lane.channel));
    ImGui::BeginDisabled(isTaken);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##line", isCurrent, ImGuiSelectableFlags_None, ImVec2(widest, 0))) picked = &lane;
    drawChannelChoice(at, channelChipWidth(), lane.channel, lane.name, lane.color, dark, at.x + widest);
    ImGui::EndDisabled();
    if (beside + ImGui::CalcTextSize(lane.name.c_str()).x > widest) tooltip(lane.name);
    if (isCurrent) ImGui::SetItemDefaultFocus();
    ImGui::PopID();
  }
  return picked;
}

bool removeButton(const char* id, const char* tip) { return markButton(id, Mark::Cross, tip); }

float removeButtonWidth() { return markWidth(); }

const char* lineRoleId(LineRole role) { return idOf(role); }

const char* timeRoleId(TimeRole role) { return idOf(role); }

void openList(TriggerViewState& state, const char* name) {
  state.listMin = ImGui::GetItemRectMin();
  state.listMax = ImGui::GetItemRectMax();
  ImGui::OpenPopup(name);
}

bool beginList(const TriggerViewState& state, const char* name) {
  const ImRect button(state.listMin, state.listMax);
  return ImGui::BeginComboPopup(ImGui::GetID(name), button, ImGuiComboFlags_HeightLargest);
}

void endList() { ImGui::EndCombo(); }

std::optional<StepKind> stepKindList(std::optional<StepKind> current, bool withAnyOf) {
  std::optional<StepKind> picked;
  const ImVec2 drawing = stepDrawingSize();
  const float textLeft = drawing.x + em();
  float widest = 0.0f;
  for (const StepKind kind : gt::kStepKinds) {
    widest = (std::max)(widest, ImGui::CalcTextSize(gt::kindPurpose(kind, currentTranslator())).x);
  }
  const ImVec2 size(textLeft + widest + em() * 0.5f, em() * 2.5f);
  for (const StepKind kind : gt::kStepKinds) {
    if (kind == StepKind::AnyOf && !withAnyOf) continue;
    ImGui::PushID(static_cast<int>(kind));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##kind", kind == current, ImGuiSelectableFlags_None, size)) picked = kind;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    constexpr bool upsideDown = false;
    drawStepKind(draw, ImVec2(at.x + em() * 0.2f, at.y + std::floor((size.y - drawing.y) / 2)), kind, upsideDown,
                 {ImGui::GetColorU32(ImGuiCol_Text), ImGui::GetColorU32(ImGuiCol_TextLink)});
    drawBoldText(ImVec2(at.x + textLeft, at.y + em() * 0.15f), gt::kindTitle(kind, currentTranslator()));
    draw->AddText(ImVec2(at.x + textLeft, at.y + em() * 1.3f), ImGui::GetColorU32(ImGuiCol_TextDisabled),
                  gt::kindPurpose(kind, currentTranslator()));
    if (kind == current) ImGui::SetItemDefaultFocus();
    ImGui::PopID();
  }
  return picked;
}

void readyNewStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, const StepPlace& place,
                  std::span<const gt::SessionDecoder> decoders) {
  if (gt::kindAt(trigger.row, place) != StepKind::Decoded) return;
  gt::takeFirstDecoder(trigger, place, state.decoderLinks, decoders);
  state.itemsToType = place;
}

bool moveTriggerStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, std::size_t from, std::size_t to) {
  if (!gt::moveStep(trigger, from, to)) return false;
  state.marks.moved(from, to);
  forgetTriggerFields(state);
  return true;
}

bool removeTriggerStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, std::size_t step) {
  if (!gt::removeStep(trigger, step)) return false;
  state.marks.removed(step, trigger.row.steps.size());
  forgetTriggerFields(state);
  return true;
}

void drawTriggerCard(TriggerViewContext& context, std::size_t step) {
  ImGui::PushID(std::format("step{}", step).c_str());
  CardParts(context, step).card();
  ImGui::PopID();
}

void drawTriggerConnector(TriggerViewContext& context, std::size_t step) {
  ImGui::PushID(std::format("step{}", step).c_str());
  CardParts(context, step).connector();
  ImGui::PopID();
}

}
