/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>

#include <imgui.h>

namespace bitoscope::gui_text_field {

enum class Commit {
  None,
  Enter,
  FocusLeft,
};

Commit committedInputText(const char* label, char* buffer, std::size_t size, ImGuiInputTextFlags flags = 0,
                          const char* hint = "");

}
