/*
 * SPDX-License-Identifier: MIT
 */

#include "replace_questions.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string>
#include <utility>

#include "path_text.h"
#include "tr.h"
#include "widgets.h"

namespace bitoscope::gui {

using display_text::pathText;

void ReplaceQuestions::ask(gui_session::SessionId session, const std::filesystem::path& path, Reason reason,
                           Answered answered) {
  if (refuses_) {
    logger_.logf(log::LogLevel::error, "file", "NOT saved to {}: file exists and nobody is asked any more",
                 pathText(path));
    answered(false);
    return;
  }
  asked_.push_back({++numbers_, session, path, reason, std::move(answered)});
}

void ReplaceQuestions::refuseFromNowOn() {
  refuses_ = true;
  for (const Asked& question : std::exchange(asked_, {})) question.answered(false);
}

std::vector<gui_popup::Question> ReplaceQuestions::questions() {
  std::vector<gui_popup::Question> questions;
  for (const Asked& question : asked_) {
    const char* const title = question.reason == Reason::ChangedMeanwhile ? tr("File changed") : tr("Replace");
    questions.push_back({.key = std::format("replace/{}", question.number),
                         .title = withId(title, "file/replace"),
                         .content = [this, number = question.number] { draw(number); }});
  }
  return questions;
}

void ReplaceQuestions::draw(std::uint64_t number) {
  const auto asked = std::ranges::find(asked_, number, &Asked::number);
  switch (asked->reason) {
  case Reason::FileExists:
  case Reason::HoldsOtherCapture:
    ImGui::TextWrapped("%s", trf("Replace {}?", pathText(asked->path.filename())).c_str());
    if (asked->reason == Reason::HoldsOtherCapture) {
      ImGui::TextWrapped("%s", tr("File holds other capture now, not this one."));
    }
    break;
  case Reason::ChangedMeanwhile:
    ImGui::TextWrapped("%s", tr("File was changed meanwhile: replace it?"));
    ImGui::TextWrapped("%s", pathText(asked->path).c_str());
    break;
  }
  ImGui::Separator();
  const bool replace = ImGui::Button(tr("Replace"));
  ImGui::SameLine();
  const bool cancel = ImGui::Button(tr("Cancel")) || escapePressed();
  if (!replace && !cancel) return;
  const Asked question = std::move(*asked);
  asked_.erase(asked);
  if (!replace) {
    const gui_session::Session* session = sessions_.find(question.session);
    logger_.logf(log::LogLevel::info, "file", "{}: Save cancelled; {} is not replaced",
                 session != nullptr ? session->name : std::to_string(question.session), pathText(question.path));
  }
  question.answered(replace);
}

}
