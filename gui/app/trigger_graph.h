/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <graph.h>
#include <row_spec.h>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitoscope::gui {

struct TriggerDiagramContext;

struct TriggerGraphState {
  struct Source {
    trigger_row::RowSpec row;
    std::string language;
    std::uint64_t words = 0;
  };
  struct Frame {
    float em = 0.0f;
    float width = 0.0f;
    std::vector<std::string> counts;
    bool operator==(const Frame&) const = default;
  };

  std::optional<Source> source;
  gui_trigger::Graph graph;
  std::optional<Frame> frame;
  gui_trigger::GraphLayout layout;
  std::optional<std::size_t> followed;
  std::optional<std::pair<float, float>> centeredFor;
  std::string tip;
};

bool drawPatternTabs(bool& graphShown);

void drawTriggerGraph(TriggerDiagramContext& context, bool& graphShown, TriggerGraphState& state);

std::vector<std::string> triggerGraphReport(const TriggerGraphState& state, std::optional<std::size_t> waitsAt,
                                            std::optional<std::size_t> selected);

}
