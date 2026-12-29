/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "row_spec.h"
#include "translator.h"
#include "vocabulary.h"

namespace bitoscope::gui_trigger {

struct GraphStep {
  std::vector<std::string> names;
  std::vector<std::string> condition;
  std::string limits;
  std::vector<std::string> endings;
  std::string tip;
  std::string backTip;
  bool operator==(const GraphStep&) const = default;
};

struct Graph {
  std::vector<GraphStep> steps;
  bool operator==(const Graph&) const = default;
};

Graph graphOf(const trigger_row::RowSpec& row, const i18n::Translator& translator,
              std::span<const trigger_items::Vocabulary> vocabularies = {});

std::string graphWaitingText(std::optional<size_t> waitsAt, const i18n::Translator& translator);

std::string graphNames(const std::vector<std::string>& names);

struct GraphMeasures {
  float em = 0.0f;
  float width = 0.0f;
  std::function<float(std::string_view)> textWidth;
  std::vector<std::string> counts;
  std::string start;
  std::string trigger;
};

struct GraphPoint {
  float x = 0.0f;
  float y = 0.0f;
};

struct GraphText {
  std::string text;
  float x = 0.0f;
  float y = 0.0f;
  float width = 0.0f;
};

struct GraphNodePlace {
  float x = 0.0f;
  float y = 0.0f;
  float halfWidth = 0.0f;
  float halfHeight = 0.0f;
  bool round = true;
  bool named = false;
  std::vector<GraphText> words;
};

struct GraphArrowPlace {
  std::vector<GraphPoint> path;
  std::vector<GraphText> labels;
};

struct GraphBox {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
};

struct GraphLayout {
  float width = 0.0f;
  float height = 0.0f;
  float badgeRadius = 0.0f;
  std::vector<GraphNodePlace> nodes;
  std::vector<std::optional<GraphArrowPlace>> into;
  std::vector<std::optional<GraphArrowPlace>> back;
  std::vector<GraphText> counts;
  std::optional<GraphPoint> start;
  std::optional<GraphText> startText;
  GraphArrowPlace last;
  GraphBox flag;
};

GraphLayout graphLayout(const Graph& graph, const GraphMeasures& measures);

GraphPoint graphBadge(const GraphNodePlace& node);

}
