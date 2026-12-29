/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string_view>

#include <imgui.h>

namespace bitoscope::gui_popup {

ImGuiID popupId(std::string_view name);

enum class Owner : std::uint64_t {};

ImGuiID popupId(std::string_view name, Owner owner);

bool open(std::string_view name, Owner owner, ImGuiPopupFlags flags = ImGuiPopupFlags_None);
bool begin(std::string_view name, Owner owner, ImGuiWindowFlags flags = ImGuiWindowFlags_None);

bool open(std::string_view name, ImGuiPopupFlags flags = ImGuiPopupFlags_None);

bool begin(std::string_view name, ImGuiWindowFlags flags = ImGuiWindowFlags_None);

bool beginModal(std::string_view name, const char* title, bool* openFlag = nullptr,
                ImGuiWindowFlags flags = ImGuiWindowFlags_None);

ImGuiID popupOverCaller();
inline bool onTop() { return popupOverCaller() == 0; }

bool rightAlignedButton(const char* label);

}
