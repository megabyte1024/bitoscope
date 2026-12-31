/*
 * SPDX-License-Identifier: MIT
 */

#include "messages.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <utility>

#include "tr.h"
#include "widgets.h"

namespace bitoscope::gui {

std::uint64_t Messages::tell(std::string title, std::string text) {
  const auto same = std::ranges::find_if(
      unread_, [&](const Message& message) { return message.title == title && message.text == text; });
  if (same != unread_.end()) return same->number;
  unread_.push_back({++told_, std::move(title), std::move(text)});
  return told_;
}

bool Messages::isUnread(std::uint64_t number) const { return std::ranges::contains(unread_, number, &Message::number); }

std::vector<gui_popup::Question> Messages::questions() {
  std::vector<gui_popup::Question> questions;
  for (const Message& message : unread_) {
    questions.push_back({.key = std::format("message/{}", message.number),
                         .title = withId(message.title.c_str(), "file/error"),
                         .content = [this, number = message.number] { draw(number); }});
  }
  return questions;
}

void Messages::draw(std::uint64_t number) {
  const auto message = std::ranges::find(unread_, number, &Message::number);
  ImGui::TextWrapped("%s", message->text.c_str());
  ImGui::Separator();
  if (okPressed()) unread_.erase(message);
}

}
