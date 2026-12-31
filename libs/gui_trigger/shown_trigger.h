/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bitoscope::gui_trigger {

struct ShownTrigger {
  std::string session;
  std::string text;
  std::vector<std::string> sentence;
  bool unsaved = false;
  std::vector<std::string> listed;
  std::vector<std::string> matches;
  std::vector<std::string> counts;
  std::optional<std::uint32_t> waitsAt;
  std::vector<std::string> note;
  std::string status;
  struct Diagram {
    std::vector<std::string> rows;
    std::string help;
    std::string tip;
    std::string problem;
    bool ghost = false;
    std::vector<std::string> graph;
  };
  std::optional<Diagram> diagram;
  struct Take {
    std::vector<std::string> lines;
    std::string text;
    bool ready = false;
  };
  std::optional<Take> take;
  std::string place;
  std::vector<std::string> problems{};
  std::vector<std::string> items{};
};

}
