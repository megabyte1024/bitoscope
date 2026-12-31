/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <log_ring.h>
#include <log_view.h>

#include <cstddef>
#include <vector>

namespace bitoscope::gui {

class LogPanel {
 public:
  explicit LogPanel(std::size_t capacity) : view_(capacity) {}

  bool take(const log::LogRing& ring);
  void beginFrame();
  void dockAtBottom(ImGuiID dockspace);
  void draw(bool& open, bool dark);

 private:
  struct Shown {
    std::vector<const log::LogRecord*> records;
    std::vector<ImGuiID> ids;
  };

  log::LogLevel drawHead(bool dark);
  Shown shownFrom(log::LogLevel minimum) const;
  bool drawLines(log::LogLevel minimum, Shown& shown, bool justShown, bool dark);
  void drawLine(const log::LogRecord& record, ImGuiID id, int index, bool dark);
  bool drawMenu(const Shown& shown);

  log::LogView view_;
  int minimumLevel_ = 1;
  bool autoScroll_ = true;
  bool justShown_ = false;
  bool grew_ = false;
  bool grewSinceFrame_ = false;
  ImGuiSelectionBasicStorage selection_;
};

}
