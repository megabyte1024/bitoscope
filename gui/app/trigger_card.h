/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <card_columns.h>
#include <card_facts.h>
#include <card_marks.h>
#include <checked_field.h>
#include <color_choice.h>
#include <row_words.h>
#include <session_decoders.h>
#include <session_follower.h>
#include <trigger_edit.h>
#include <trigger_json.h>
#include <trigger_places.h>
#include <trigger_texts.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace bitoscope::gui {

struct TriggerLane {
  std::uint32_t channel = 0;
  std::string name;
  waveform_view::ColorChoice color;
  bool captured = false;
};

struct TriggerViewState {
  struct OpenTime {
    gui_trigger::StepPlace place;
    gui_trigger::TimeRole role = gui_trigger::TimeRole::Within;
    bool focusAsked = false;
    bool wasActive = false;
  };
  struct PickedValueRule {
    gui_trigger::StepPlace place;
    gui_trigger::ValueRule rule = gui_trigger::ValueRule::Is;
  };
  struct TypedId {
    std::size_t step = 0;
    std::optional<std::size_t> part;
    gui_trigger::StepKind kind = gui_trigger::StepKind::Edge;
    std::string field;
    auto operator<=>(const TypedId&) const = default;
  };
  struct TypedField {
    gui_text_field::CheckedField field;
    bool isShown = false;
  };

  gui_trigger::CardMarks marks;
  std::optional<OpenTime> openTime;
  std::optional<PickedValueRule> pickedValueRule;
  std::map<TypedId, TypedField> typed;
  struct AwaitedDecoder {
    gui_trigger::StepPlace place;
    std::vector<std::string> known;
  };
  gui_trigger::DecoderLinks decoderLinks;
  gui_trigger::SessionFollower follower;
  gui_trigger::RowWordsCache words;
  std::optional<gui_trigger::StepPlace> itemsToType;
  std::optional<AwaitedDecoder> awaitedDecoder;
  std::vector<std::string> itemsShown;
  gui_trigger::TriggerTexts texts;
  ImVec2 listMin;
  ImVec2 listMax;
  bool paneScrolls = false;
  std::optional<bool> openLines;
  bool linesMissing = false;
  std::string linesNote;
};

using TriggerEdit = std::function<bool(trigger_file::TriggerFile& trigger, TriggerViewState& state)>;

struct TriggerViewContext {
  const trigger_file::TriggerFile& trigger;
  TriggerViewState& state;
  std::span<const TriggerLane> lanes;
  std::uint64_t rateMilliHz = 0;
  bool dark = false;
  std::vector<TriggerEdit> edits;
  std::optional<std::uint32_t> channelToCapture;
  std::vector<std::string> counts;
  std::optional<std::size_t> waitsAt;
  std::span<const gui_trigger::SessionDecoder> decoders{};
  std::optional<gui_trigger::StepPlace> addDecoder{};
};

void openList(TriggerViewState& state, const char* name);

bool beginList(const TriggerViewState& state, const char* name);

void endList();

const TriggerLane* channelList(std::span<const TriggerLane> lanes, std::optional<std::uint32_t> current,
                               std::span<const std::uint32_t> taken, bool dark);

bool removeButton(const char* id, const char* tip);

float removeButtonWidth();

const char* lineRoleId(gui_trigger::LineRole role);

const char* timeRoleId(gui_trigger::TimeRole role);

std::optional<gui_trigger::StepKind> stepKindList(std::optional<gui_trigger::StepKind> current, bool withAnyOf);

bool moveTriggerStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, std::size_t from, std::size_t to);

bool removeTriggerStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, std::size_t step);

void forgetTriggerFields(TriggerViewState& state);

void forgetHiddenTriggerFields(TriggerViewState& state);

void readyNewStep(trigger_file::TriggerFile& trigger, TriggerViewState& state, const gui_trigger::StepPlace& place,
                  std::span<const gui_trigger::SessionDecoder> decoders);

void drawTriggerCard(TriggerViewContext& context, std::size_t step);

void drawTriggerConnector(TriggerViewContext& context, std::size_t step);

}
