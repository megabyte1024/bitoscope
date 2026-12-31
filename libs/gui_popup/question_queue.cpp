/*
 * SPDX-License-Identifier: MIT
 */

#include "question_queue.h"

#include <algorithm>
#include <utility>

#include <imgui_internal.h>

#include "popup.h"

namespace bitoscope::gui_popup {

const Question* QuestionQueue::turnOf(std::span<const Question> wanted) {
  std::erase_if(arrived_, [&](const std::string& key) { return !std::ranges::contains(wanted, key, &Question::key); });
  for (const Question& question : wanted) {
    if (!std::ranges::contains(arrived_, question.key)) arrived_.push_back(question.key);
  }
  const Question* first = nullptr;
  for (const std::string& key : arrived_) {
    const Question& question = *std::ranges::find(wanted, key, &Question::key);
    if (!question.givesWay) return &question;
    if (first == nullptr) first = &question;
  }
  return first;
}

void QuestionQueue::closeShown() {
  if (popup_ != 0 && popupOverCaller() == popup_) {
    constexpr bool focusBelow = true;
    ImGui::ClosePopupToLevel(ImGui::GetCurrentContext()->BeginPopupStack.Size, focusBelow);
  }
  popup_ = 0;
}

void QuestionQueue::draw(std::span<const Question> wanted, float width) {
  const Question* const turn = turnOf(wanted);
  const std::string key = turn != nullptr ? turn->key : std::string();
  if (std::exchange(shown_, key) != key) closeShown();
  if (turn == nullptr) return;
  questionBox(turn->title.c_str(), width, turn->content);
  popup_ = popupOverCaller();
}

void questionBox(const char* title, float width, const std::function<void()>& content) {
  if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  ImGui::SetNextWindowSize(ImVec2(width, 0));
  if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  content();
  ImGui::EndPopup();
}

}
