/*
 * SPDX-License-Identifier: MIT
 */

#include "widgets.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>

#include <popup.h>

#include "tr.h"

namespace bitoscope::gui {

void tooltip(const char* text) {
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", text);
  }
}

void disabledText(const std::string& text) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
}

bool comboOf(const char* label, int& index, const std::vector<std::string>& items) {
  if (items.empty()) return false;
  bool changed = false;
  index = std::clamp(index, 0, static_cast<int>(items.size()) - 1);
  if (ImGui::BeginCombo(label, items[static_cast<std::size_t>(index)].c_str())) {
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
      const bool selected = i == index;
      ImGui::PushID(i);
      const bool clicked = ImGui::Selectable(items[static_cast<std::size_t>(i)].c_str(), selected);
      ImGui::PopID();
      if (clicked) {
        index = i;
        changed = true;
      }
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  return changed;
}

void alignButtonsRight(const std::vector<const char*>& labels) {
  const ImGuiStyle& style = ImGui::GetStyle();
  float width = style.ItemSpacing.x * static_cast<float>(labels.size() - 1);
  for (const char* label : labels) {
    width += ImGui::CalcTextSize(label).x + style.FramePadding.x * 2;
  }
  const float room = ImGui::GetContentRegionAvail().x;
  if (room > width) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - width);
  }
}

bool buttonIf(bool enabled, const char* label) {
  ImGui::BeginDisabled(!enabled);
  const bool pressed = ImGui::Button(label);
  ImGui::EndDisabled();
  return pressed;
}

bool escapePressed() {
  constexpr bool repeat = false;
  return ImGui::IsKeyPressed(ImGuiKey_Escape, repeat);
}

bool okPressed() {
  constexpr bool repeat = false;
  return gui_popup::rightAlignedButton(tr("OK")) || escapePressed() || ImGui::IsKeyPressed(ImGuiKey_Enter, repeat);
}

}
