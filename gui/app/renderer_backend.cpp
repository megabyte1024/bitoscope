/*
 * SPDX-License-Identifier: MIT
 */

#include "renderer_backend.h"

#include <imgui.h>

#include <utility>

namespace bitoscope::gui {

void shutRendererBackendDown(void (*shutdown)()) {
  ImGuiViewport* const main = ImGui::GetMainViewport();
  void* const user = std::exchange(main->PlatformUserData, nullptr);
  void* const handle = main->PlatformHandle;
  shutdown();
  main->PlatformUserData = user;
  main->PlatformHandle = handle;
}

}
