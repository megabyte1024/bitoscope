/*
 * SPDX-License-Identifier: MIT
 */

#include "dock_focus.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace bitoscope::gui_dock_focus {

void bringToFrontBeforeBegin(const char* windowName) {
  ImGui::SetNextWindowFocus();
  if (const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
      window != nullptr && window->DockNode != nullptr && window->DockNode->TabBar != nullptr) {
    window->DockNode->TabBar->NextSelectedTabId = window->TabId;
  }
}

bool isLaidOut(const char* windowName) {
  const ImGuiWindow* window = ImGui::FindWindowByName(windowName);
  if (window == nullptr || !window->WasActive) return false;
  const ImGuiDockNode* node = window->DockNode;
  if (node == nullptr) return window->DockId == 0;
  if (node->TabBar == nullptr) return node->Windows.Size == 1;
  return ImGui::TabBarFindTabByID(node->TabBar, window->TabId) != nullptr;
}

}
