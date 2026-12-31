/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <question_queue.h>

#include <cstdint>
#include <string>
#include <vector>

namespace bitoscope::gui {

class Messages {
 public:
  Messages() = default;
  Messages(const Messages&) = delete;
  Messages& operator=(const Messages&) = delete;

  std::uint64_t tell(std::string title, std::string text);
  bool isUnread(std::uint64_t number) const;
  std::vector<gui_popup::Question> questions();

 private:
  struct Message {
    std::uint64_t number = 0;
    std::string title;
    std::string text;
  };

  void draw(std::uint64_t number);

  std::vector<Message> unread_;
  std::uint64_t told_ = 0;
};

}
