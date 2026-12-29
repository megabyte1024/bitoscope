/*
 * SPDX-License-Identifier: MIT
 */

#include "text_field.h"

namespace bitoscope::gui_text_field {

Commit committedInputText(const char* label, char* buffer, std::size_t size, ImGuiInputTextFlags flags,
                          const char* hint) {
  if (ImGui::InputTextWithHint(label, hint, buffer, size, flags | ImGuiInputTextFlags_EnterReturnsTrue)) {
    return Commit::Enter;
  }
  if (ImGui::IsItemDeactivatedAfterEdit() && !ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    return Commit::FocusLeft;
  }
  return Commit::None;
}

}
