/*
 * SPDX-License-Identifier: MIT
 */

#include "gui_app.h"

#include <interaction.h>
#include <session_save.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "numbers_as_text.h"
#include "path_text.h"
#include "tr.h"
#include "typed_path.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace gc = bitoscope::gui_capture;
namespace gsf = bitoscope::gui_session_file;

namespace {

struct Chip {
  const gc::HistoryEntry* entry = nullptr;
  std::string label;
  float left = 0.0f;
  float width = 0.0f;
};

std::string clockText(const gsf::CivilTime& when) {
  return std::format("{:02}:{:02}:{:02}", when.hour, when.minute, when.second);
}

std::string samplesLine(const gc::CaptureOutcome& capture) {
  const std::string stored = display_text::withThousands(capture.storedSamples);
  const std::string requested = display_text::withThousands(capture.requestedSamples);
  switch (capture.kind) {
  case gc::OutcomeKind::ShortMemory:
    return trf("{} of {} samples, memory full", stored, requested);
  case gc::OutcomeKind::ShortStoppedByUser:
    return trf("{} of {} samples, stopped by user", stored, requested);
  case gc::OutcomeKind::ShortStoppedWithSession:
    return trf("{} of {} samples, stopped with session", stored, requested);
  case gc::OutcomeKind::Complete:
  case gc::OutcomeKind::Failed:
    break;
  }
  return trf("{} samples", stored);
}

std::string chipTip(const gc::HistoryEntry& entry) {
  const gsf::CivilTime when = gsf::localCivilTime(entry.at);
  const std::string at = std::format("{:04}-{:02}-{:02} {}", when.year, when.month, when.day, clockText(when));
  std::string rest = entry.capture ? samplesLine(*entry.capture) : entry.failure;
  if (entry.capture && entry.capture->saving->file()) {
    const std::filesystem::path file = typed_text::pathOf(entry.capture->saving->file()->path);
    rest += std::format("\n{}", trf("Saved to {}", display_text::pathText(file.filename())));
  }
  return std::format("{}\n{}", at, rest);
}

std::string shownLine(std::uint64_t number) {
  return trf("Capture {} is shown, new ones are only listed", display_text::withThousands(number));
}

}

float GuiApp::repeatStripHeight() {
  return ImGui::GetFrameHeight() + ImGui::GetStyle().ScrollbarSize;
}

void GuiApp::chooseCapture(SessionUi& ui, std::uint64_t number) {
  const gc::HistoryChoice choice = ui.history.choose(number);
  if (choice == gc::HistoryChoice::Nothing) return;
  ui.nextShown.drop();
  ui.history.hold(std::nullopt);
  if (choice == gc::HistoryChoice::Request) ui.nextShown.request(number);
}

void GuiApp::drawRepeatStrip(SessionUi& ui) {
  const ImGuiStyle& style = ImGui::GetStyle();
  std::optional<std::uint64_t> chosen;

  ImGui::BeginDisabled(ui.capture.running() && !ui.runBehindShown);
  const auto button = [&](const char* label, const char* id, std::optional<std::uint64_t> target) {
    ImGui::BeginDisabled(!target.has_value());
    if (ImGui::Button(withId(label, id).c_str())) chosen = target;
    ImGui::EndDisabled();
    ImGui::SameLine(0, style.ItemInnerSpacing.x);
  };
  button(tr("Previous"), "strip/previous", ui.history.older());
  button(tr("Next"), "strip/next", ui.history.newer());
  button(tr("Newest"), "strip/newest", ui.history.selected() ? ui.history.newest() : std::nullopt);

  ImGui::SameLine(0, style.ItemSpacing.x);
  const float lineStart = ImGui::GetCursorPosX();
  const float lineWidth = (std::max)(ImGui::CalcTextSize(shownLine(ui.history.newest().value_or(0)).c_str()).x,
                                     ImGui::CalcTextSize(tr("Newest is shown")).x);
  const auto notFollowed = ui.history.shownNotFollowed();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(notFollowed ? shownLine(*notFollowed).c_str() : tr("Newest is shown"));
  ImGui::SameLine(lineStart + lineWidth + style.ItemSpacing.x * 2);

  std::vector<Chip> chips;
  float total = 0.0f;
  const Chip* target = nullptr;
  for (const gc::HistoryEntry& entry : ui.history.entries()) {
    Chip chip{&entry,
              std::format("{}  {}", display_text::withThousands(entry.number), clockText(gsf::localCivilTime(entry.at))),
              total, 0.0f};
    chip.width = ImGui::CalcTextSize(chip.label.c_str()).x + style.FramePadding.x * 2;
    total += chip.width + style.ItemInnerSpacing.x;
    chips.push_back(std::move(chip));
  }
  total -= style.ItemInnerSpacing.x;
  for (const Chip& chip : chips) {
    const gc::HistoryMark mark = ui.history.markOf(*chip.entry);
    if (mark == gc::HistoryMark::Wished || (mark == gc::HistoryMark::Shown && target == nullptr)) target = &chip;
  }
  const bool following = !ui.history.selected().has_value();
  if (following && !chips.empty()) target = &chips.back();

  const float visible = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
  if (target != nullptr) {
    const StripAim aim{target->entry->number, target->left, total, visible};
    if (aim != ui.stripAim) {
      ui.stripAim = aim;
      const float nearest =
        static_cast<float>(waveform_view::scrollToShowRow(ui.stripScroll, visible, target->left, target->width));
      const float scroll = following ? total - visible : nearest;
      ImGui::SetNextWindowScroll(ImVec2((std::max)(0.0f, scroll), 0.0f));
    }
  }
  ImGui::SetNextWindowContentSize(ImVec2(total, 0.0f));
  if (ImGui::BeginChild("captures", ImVec2(visible, repeatStripHeight()), ImGuiChildFlags_None,
                        ImGuiWindowFlags_HorizontalScrollbar)) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float scale = look_.scale();
    for (std::size_t i = 0; i < chips.size(); ++i) {
      const Chip& chip = chips[i];
      const bool failed = !chip.entry->capture.has_value();
      if (i > 0) ImGui::SameLine(0, style.ItemInnerSpacing.x);
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::InvisibleButton("capture", ImVec2(chip.width, ImGui::GetFrameHeight())) && !failed) {
        chosen = chip.entry->number;
      }
      const ImVec2 min = ImGui::GetItemRectMin();
      const ImVec2 max = ImGui::GetItemRectMax();
      const gc::HistoryMark mark = ui.history.markOf(*chip.entry);
      const ImGuiCol fill = mark == gc::HistoryMark::Shown        ? ImGuiCol_Header
                            : !failed && ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered
                                                                : ImGuiCol_Button;
      draw->AddRectFilled(min, max, ImGui::GetColorU32(fill), style.FrameRounding);
      if (mark != gc::HistoryMark::None) {
        const float thickness = (mark == gc::HistoryMark::Shown ? 2.0f : 1.0f) * scale;
        const ImGuiCol frame = mark == gc::HistoryMark::Shown ? ImGuiCol_Header : ImGuiCol_TextDisabled;
        addEdgeCentredOutline(draw, ImVec2(min.x + scale, min.y + scale), ImVec2(max.x - scale, max.y - scale),
                              ImGui::GetColorU32(frame), style.FrameRounding, thickness);
      }
      draw->AddText(ImVec2(min.x + style.FramePadding.x, min.y + style.FramePadding.y),
                    failed ? ImGui::GetColorU32(errorTextColor(look_.dark())) : ImGui::GetColorU32(ImGuiCol_Text),
                    chip.label.c_str());
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) &&
          ImGui::BeginTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30);
        ImGui::TextUnformatted(chipTip(*chip.entry).c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
      }
      ImGui::PopID();
    }
    const float wheel = ImGui::GetIO().MouseWheel;
    if (wheel != 0.0f && ImGui::IsWindowHovered()) {
      ImGui::SetScrollX(ImGui::GetScrollX() - wheel * ImGui::GetFontSize() * 3);
    }
    ui.stripScroll = ImGui::GetScrollX();
  }
  ImGui::EndChild();
  ImGui::EndDisabled();

  if (chosen) chooseCapture(ui, *chosen);
}

}
