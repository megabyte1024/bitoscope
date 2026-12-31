/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <logger.h>
#include <question_queue.h>
#include <session_list.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace bitoscope::gui {

class ReplaceQuestions {
 public:
  enum class Reason { FileExists, HoldsOtherCapture, ChangedMeanwhile };
  using Answered = std::function<void(bool replace)>;

  ReplaceQuestions(const gui_session::SessionList& sessions, log::Logger& logger) : sessions_(sessions), logger_(logger) {}
  ReplaceQuestions(const ReplaceQuestions&) = delete;
  ReplaceQuestions& operator=(const ReplaceQuestions&) = delete;

  void ask(gui_session::SessionId session, const std::filesystem::path& path, Reason reason, Answered answered);
  void refuseFromNowOn();
  std::vector<gui_popup::Question> questions();

 private:
  struct Asked {
    std::uint64_t number = 0;
    gui_session::SessionId session = 0;
    std::filesystem::path path;
    Reason reason = Reason::FileExists;
    Answered answered;
  };

  void draw(std::uint64_t number);

  const gui_session::SessionList& sessions_;
  log::Logger& logger_;
  std::vector<Asked> asked_;
  std::uint64_t numbers_ = 0;
  bool refuses_ = false;
};

}
