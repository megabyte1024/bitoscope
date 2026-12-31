/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace bitoscope::gui_popup {

struct Question {
  std::string key;
  std::string title;
  std::function<void()> content;
  bool givesWay = false;
};

class QuestionQueue {
 public:
  void draw(std::span<const Question> wanted, float width);

 private:
  const Question* turnOf(std::span<const Question> wanted);
  void closeShown();

  std::vector<std::string> arrived_;
  std::string shown_;
  ImGuiID popup_ = 0;
};

void questionBox(const char* title, float width, const std::function<void()>& content);

}
