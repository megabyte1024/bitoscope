/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <diagram.h>
#include <diagram_edit.h>
#include <diagram_gesture.h>
#include <diagram_ghost.h>
#include <diagram_ink.h>
#include <diagram_layout.h>
#include <row_spec.h>
#include <trigger_json.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "trigger_card.h"
#include "trigger_graph.h"

namespace bitoscope::gui {

struct TriggerDiagramState {
  struct Around {
    std::vector<std::uint32_t> addedChannels;
    std::vector<std::string> addedNames;
    std::string language;
    std::uint64_t words = 0;
    bool operator==(const Around&) const = default;
  };
  struct Source {
    trigger_row::RowSpec row;
    Around around;
  };
  struct Frame {
    float em = 0.0f;
    float width = 0.0f;
    float rowPitch = 0.0f;
    std::vector<std::string> counts;
    std::vector<float> keptEdges;
    ImGuiID window = 0;
    bool operator==(const Frame&) const = default;
  };
  struct Planned {
    gui_trigger::DiagramAsk ask;
    gui_trigger::DiagramPlan plan;
    gui_trigger::Diagram diagram;
    std::vector<float> pointer;
    gui_trigger::DiagramGhost ghost;
    gui_trigger::DiagramLayout layout;
  };
  struct Typing {
    gui_trigger::TimeField field;
    std::array<char, 64> text{};
    bool focusAsked = false;
    bool wasActive = false;
    std::string problem;
  };

  bool open = false;
  bool graphShown = false;
  TriggerGraphState graph;
  float height = 0.0f;
  float splitterGrabOffset = 0.0f;

  std::vector<std::uint32_t> addedChannels;
  std::optional<Source> source;
  gui_trigger::Diagram diagram;
  std::optional<Frame> frame;
  gui_trigger::DiagramLayout layout;
  std::vector<gui_trigger::RowInk> inks;
  std::vector<ImGuiID> ids;
  std::vector<std::size_t> order;
  std::vector<float> keptEdges;

  gui_trigger::DiagramGesture gesture;
  std::optional<Planned> planned;
  std::optional<Typing> typing;
  std::string refusal;
  std::optional<std::size_t> rowToPick;
  bool tipAtOnce = false;
  std::optional<ImVec2> actedAt;
  std::optional<std::size_t> selectedSeen;
  std::optional<std::size_t> stepToShow;
  ImGuiID focusSeen = 0;

  std::string help;
  std::string tip;
};

struct TriggerDiagramContext {
  const trigger_file::TriggerFile& trigger;
  TriggerViewState& view;
  std::span<const TriggerLane> lanes;
  bool dark = false;
  bool readOnly = false;
  float nameWidth = 0.0f;
  std::vector<std::string> counts;
  std::optional<std::size_t> waitsAt;
  std::optional<gui_trigger::DiagramPlan> taken;
  std::string takeRefusal{};
  bool takeAsked = false;
  bool tabChanged = false;
  std::optional<gui_trigger::StepKind> addKind{};
  std::span<const trigger_items::Vocabulary> vocabularies{};
  std::uint64_t wordsVersion = 0;
};

bool ghostShown(const TriggerDiagramState& state);

float leastTriggerDiagramHeight();

void drawTriggerDiagram(TriggerDiagramContext& context, TriggerDiagramState& state);

void drawTriggerPreview(TriggerDiagramContext& context, TriggerDiagramState& state);

}
