/*
 * SPDX-License-Identifier: MIT
 */

#include "log_panel.h"

#include <imgui_internal.h>

#include <log_copy.h>
#include <log_scroll.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <string>
#include <utility>

#include "tr.h"
#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

constexpr const char* kLogId = "log";
constexpr const char* kMenuId = "log menu";

std::string timeOfDay(std::chrono::system_clock::time_point when) {
  const auto seconds = std::chrono::floor<std::chrono::seconds>(when);
  try {
    return std::format("{:%H:%M:%S}", std::chrono::zoned_time(std::chrono::current_zone(), seconds));
  } catch (const std::exception&) {
    return std::format("{:%H:%M:%S}", seconds);
  }
}

const char* levelLabel(log::LogLevel level) {
  switch (level) {
  case log::LogLevel::debug:
    return tr("debug");
  case log::LogLevel::warning:
    return tr("warning");
  case log::LogLevel::error:
    return tr("error");
  case log::LogLevel::info:
  case log::LogLevel::unspecified:
    break;
  }
  return tr("info");
}

std::string selectedText(const std::vector<const log::LogRecord*>& records, const std::vector<ImGuiID>& ids,
                         const ImGuiSelectionBasicStorage& selection) {
  std::vector<const log::LogRecord*> picked;
  std::vector<std::string> times;
  for (std::size_t i = 0; i < records.size(); ++i) {
    if (selection.Contains(ids[i])) {
      picked.push_back(records[i]);
      times.push_back(timeOfDay(records[i]->timestamp));
    }
  }
  std::vector<gui_format::LogCopyLine> lines;
  lines.reserve(picked.size());
  for (std::size_t i = 0; i < picked.size(); ++i) {
    lines.push_back({times[i], levelLabel(picked[i]->level), picked[i]->source, picked[i]->message});
  }
  return gui_format::logCopyText(lines);
}

}

bool LogPanel::take(const log::LogRing& ring) {
  const bool grew = view_.update(ring) != 0;
  grewSinceFrame_ = grewSinceFrame_ || grew;
  return grew;
}

void LogPanel::beginFrame() { grew_ = std::exchange(grewSinceFrame_, false); }

void LogPanel::dockAtBottom(ImGuiID dockspace) {
  const ImGuiDockNode* root = ImGui::DockBuilderGetNode(dockspace);
  if (root == nullptr || root->IsSplitNode()) {
    return;
  }
  ImGuiID rest = 0;
  const ImGuiID bottom = ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Down, 0.28f, nullptr, &rest);
  ImGui::DockBuilderDockWindow(withId("", kLogId).c_str(), bottom);
  ImGui::DockBuilderFinish(dockspace);
}

void LogPanel::draw(bool& open, bool dark) {
  if (!ImGui::Begin(withId(tr("Log"), kLogId).c_str(), &open)) {
    justShown_ = true;
    ImGui::End();
    return;
  }
  const bool justShown = std::exchange(justShown_, false) || ImGui::IsWindowAppearing();
  const log::LogLevel minimum = drawHead(dark);
  Shown shown;
  bool copy = drawLines(minimum, shown, justShown, dark);
  if (ImGui::BeginPopup(kMenuId)) {
    copy |= drawMenu(shown);
    ImGui::EndPopup();
  }
  if (copy && selection_.Size > 0) {
    ImGui::SetClipboardText(selectedText(shown.records, shown.ids, selection_).c_str());
  }
  ImGui::End();
}

log::LogLevel LogPanel::drawHead(bool dark) {
  static constexpr std::array<log::LogLevel, 4> kLevels{log::LogLevel::debug, log::LogLevel::info,
                                                        log::LogLevel::warning, log::LogLevel::error};
  std::vector<std::string> levels;
  for (log::LogLevel level : kLevels) {
    levels.emplace_back(levelLabel(level));
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0f);
  comboOf(withId(tr("Level"), "level").c_str(), minimumLevel_, levels);
  ImGui::SameLine();
  ImGui::Checkbox(tr("Auto-scroll"), &autoScroll_);
  const log::LogLevel minimum = kLevels[static_cast<std::size_t>(minimumLevel_)];
  ImGui::SameLine();
  const std::size_t shown = view_.shownCount(minimum);
  ImGui::TextDisabled("%s", trfn("{} line shown", "{} lines shown", shown, shown).c_str());
  if (view_.missed() != 0) {
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
    ImGui::TextUnformatted(trfn("missed {} line", "missed {} lines", view_.missed(), view_.missed()).c_str());
    ImGui::PopStyleColor();
  }
  return minimum;
}

LogPanel::Shown LogPanel::shownFrom(log::LogLevel minimum) const {
  Shown shown;
  std::uint64_t number = view_.firstNumber();
  for (const log::LogRecord& record : view_.records()) {
    if (log::LogView::shown(record, minimum)) {
      shown.records.push_back(&record);
      shown.ids.push_back(static_cast<ImGuiID>(number));
    }
    ++number;
  }
  return shown;
}

bool LogPanel::drawLines(log::LogLevel minimum, Shown& shown, bool justShown, bool dark) {
  const ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_BordersOuter | ImGuiTableFlags_SizingFixedFit;
  const ImGuiID menuThatTableDoesNotClose = ImGui::GetID(kMenuId);
  if (!ImGui::BeginTable("lines", 4, flags)) {
    return false;
  }
  ImGui::TableSetupScrollFreeze(0, 0);
  ImGui::TableSetupColumn("time");
  ImGui::TableSetupColumn("level");
  ImGui::TableSetupColumn("source");
  ImGui::TableSetupColumn("message");
  shown = shownFrom(minimum);
  selection_.UserData = &shown.ids;
  selection_.AdapterIndexToStorageId = [](ImGuiSelectionBasicStorage* self, int index) {
    return (*static_cast<const std::vector<ImGuiID>*>(self->UserData))[static_cast<std::size_t>(index)];
  };
  const int count = static_cast<int>(shown.records.size());
  const ImGuiMultiSelectFlags selectFlags = ImGuiMultiSelectFlags_ClearOnEscape | ImGuiMultiSelectFlags_ClearOnClickVoid |
                                            ImGuiMultiSelectFlags_BoxSelect1d;
  ImGuiMultiSelectIO* selectIo = ImGui::BeginMultiSelect(selectFlags, selection_.Size, count);
  selection_.ApplyRequests(selectIo);
  ImGuiListClipper clipper;
  clipper.Begin(count);
  if (selectIo->RangeSrcItem != -1) {
    clipper.IncludeItemByIndex(static_cast<int>(selectIo->RangeSrcItem));
  }
  while (clipper.Step()) {
    for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
      drawLine(*shown.records[static_cast<std::size_t>(i)], shown.ids[static_cast<std::size_t>(i)], i, dark);
    }
  }
  if (gui_format::logShouldScrollToNewest(autoScroll_, grew_, justShown)) {
    ImGui::SetScrollHereY(1.0f);
  }
  selectIo = ImGui::EndMultiSelect();
  selection_.ApplyRequests(selectIo);
  const bool copy = ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C);
  if (ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup(menuThatTableDoesNotClose);
  }
  ImGui::EndTable();
  return copy;
}

void LogPanel::drawLine(const log::LogRecord& record, ImGuiID id, int index, bool dark) {
  const bool problem = record.level == log::LogLevel::error || record.level == log::LogLevel::warning;
  if (problem) {
    ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  }
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::PushID(static_cast<int>(id));
  ImGui::SetNextItemSelectionUserData(index);
  ImGui::Selectable(timeOfDay(record.timestamp).c_str(), selection_.Contains(id), ImGuiSelectableFlags_SpanAllColumns);
  ImGui::PopID();
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(levelLabel(record.level));
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(record.source.c_str());
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(record.message.c_str());
  if (problem) {
    ImGui::PopStyleColor();
  }
}

bool LogPanel::drawMenu(const Shown& shown) {
  const bool copy = ImGui::MenuItem(tr("Copy"), ImGui::GetKeyChordName(ImGuiMod_Ctrl | ImGuiKey_C), false,
                                    selection_.Size > 0);
  if (ImGui::MenuItem(tr("Select all"), ImGui::GetKeyChordName(ImGuiMod_Ctrl | ImGuiKey_A), false,
                      !shown.ids.empty())) {
    for (ImGuiID id : shown.ids) {
      selection_.SetItemSelected(id, true);
    }
  }
  return copy;
}

}
