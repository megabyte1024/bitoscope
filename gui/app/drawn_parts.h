/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <imgui.h>

#include <color_choice.h>
#include <session_list.h>

#include <cfloat>
#include <cstdint>
#include <string>
#include <string_view>

namespace bitoscope::gui {

inline constexpr float kNeverWrap = 0.0f;

ImU32 dimmedWhenDisabled(waveform_view::Rgb8 color);

ImU32 textColorNeverDimmed();

void boldText(const std::string& text, float wrapWidth = kNeverWrap);

void drawBoldText(ImVec2 at, const char* text, float right = FLT_MAX);

void fieldRefusal(std::string_view why, bool dark);

void drawSessionOfQuestion(const gui_session::SessionList& sessions, gui_session::SessionId id);

float channelChipWidth();

enum class ItemLook { Asked, Any, Wrong, Ghost };

void drawItemBox(ImVec2 min, ImVec2 max, const std::string& text, ItemLook look, bool dark);

void drawDecoderMark(ImVec2 at, float width);

void drawTriggerFlag(ImVec2 leftTop, float bottom, const char* text, bool dark);

void drawChannelChoice(ImVec2 at, float chipWidth, std::uint32_t channel, std::string_view name,
                       const waveform_view::ColorChoice& color, bool dark, float right = FLT_MAX);

}
