/*
 * SPDX-License-Identifier: MIT
 */

#include "drawn_parts.h"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "widgets.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

float boldOffset() { return (std::max)(1.0f, std::round(ImGui::GetFontSize() / kFontSizeBase)); }

}

void drawBoldText(ImVec2 at, const char* text, float right) {
  const float bottom = at.y + ImGui::GetTextLineHeight();
  for (const float offset : {0.0f, boldOffset()}) {
    const float end = right + offset;
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(at.x + offset, at.y), ImVec2(end, bottom), end, text,
                              nullptr, nullptr);
  }
}

ImU32 dimmedWhenDisabled(waveform_view::Rgb8 color) {
  return ImGui::GetColorU32(IM_COL32(color.r, color.g, color.b, 255));
}

ImU32 textColorNeverDimmed() {
  return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyle().Colors[ImGuiCol_Text]);
}

void boldText(const std::string& text, float wrapWidth) {
  ImGui::PushTextWrapPos(wrapWidth > kNeverWrap ? ImGui::GetCursorPosX() + wrapWidth : -1.0f);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  const ImVec2 at = ImGui::GetItemRectMin();
  ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(at.x + boldOffset(), at.y),
                                      ImGui::GetColorU32(ImGuiCol_Text), text.c_str(), nullptr, wrapWidth);
}

float channelChipWidth() {
  const float height = ImGui::GetTextLineHeight();
  return (std::max)(height, std::round(ImGui::CalcTextSize("00").x + height / 3));
}

void fieldRefusal(std::string_view why, bool dark) {
  if (why.empty()) return;
  ImGui::PushStyleColor(ImGuiCol_Text, errorTextColor(dark));
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted(why.data(), why.data() + why.size());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

void drawSessionOfQuestion(const gui_session::SessionList& sessions, gui_session::SessionId id) {
  if (sessions.sessions().size() > 1) disabledText(sessions.find(id)->name);
}

void drawItemBox(ImVec2 min, ImVec2 max, const std::string& text, ItemLook look, bool dark) {
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float em = ImGui::GetFontSize();
  const float rounding = ImGui::GetStyle().FrameRounding;
  const float outline = (std::max)(1.0f, std::round(em / kFontSizeBase));
  const bool any = look == ItemLook::Any;
  const bool quiet = any || look == ItemLook::Wrong;
  const ImVec4 problem = errorTextColor(dark);
  const ImVec4 edge = look == ItemLook::Wrong ? problem
                                              : ImGui::GetStyleColorVec4(any ? ImGuiCol_Border : ImGuiCol_CheckMark);
  draw->AddRectFilled(min, max, ImGui::GetColorU32(quiet ? ImGuiCol_FrameBg : ImGuiCol_Header), rounding);
  addEdgeCentredOutline(draw, min, max, ImGui::GetColorU32(edge), rounding, outline);
  const ImVec2 size = ImGui::CalcTextSize(text.c_str());
  const float pad = std::round(em * 0.25f);
  const float left = (std::max)(min.x + pad, std::round((min.x + max.x - size.x) / 2));
  const float top = std::round((min.y + max.y - size.y) / 2);
  const ImGuiCol color = look == ItemLook::Ghost ? ImGuiCol_CheckMark : any ? ImGuiCol_TextDisabled : ImGuiCol_Text;
  ImGui::PushStyleColor(ImGuiCol_Text, look == ItemLook::Wrong ? problem : ImGui::GetStyleColorVec4(color));
  ImGui::RenderTextEllipsis(draw, ImVec2(left, top), ImVec2(max.x - pad, top + size.y), max.x - pad, text.c_str(),
                            nullptr, nullptr);
  ImGui::PopStyleColor();
}

void drawDecoderMark(ImVec2 at, float width) {
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float em = ImGui::GetFontSize();
  const float thin = (std::max)(1.0f, std::round(em / kFontSizeBase));
  const float left = std::round(at.x + width / 2 - em * 0.5f);
  const float bar = std::round(left + em * 0.75f);
  const float middle = std::round(at.y + ImGui::GetTextLineHeight() / 2);
  const float step = std::round(em * 0.3f);
  const auto across = [&](float y, float right, ImGuiCol color) {
    draw->AddRectFilled(ImVec2(left, y), ImVec2(right, y + thin), ImGui::GetColorU32(color));
  };
  across(middle - step, bar - thin, ImGuiCol_Text);
  across(middle, left + em, ImGuiCol_Text);
  across(middle + step, bar - thin, ImGuiCol_Text);
  draw->AddRectFilled(ImVec2(bar, middle - step - thin), ImVec2(bar + 2 * thin, middle + step + 2 * thin),
                      ImGui::GetColorU32(ImGuiCol_CheckMark));
}

void drawTriggerFlag(ImVec2 leftTop, float bottom, const char* text, bool dark) {
  const float em = ImGui::GetFontSize();
  const float right = leftTop.x + ImGui::CalcTextSize(text).x + em;
  const float middle = (leftTop.y + bottom) / 2;
  const std::array<ImVec2, 5> shape{leftTop, ImVec2(right, leftTop.y), ImVec2(right + em * 0.5f, middle),
                                    ImVec2(right, bottom), ImVec2(leftTop.x, bottom)};
  ImDrawList* draw = ImGui::GetWindowDrawList();
  draw->AddConvexPolyFilled(shape.data(), static_cast<int>(shape.size()), ImGui::GetColorU32(triggerPointColor(dark)));
  const ImVec2 size = ImGui::CalcTextSize(text);
  draw->AddText(ImVec2(std::round((leftTop.x + right - size.x) / 2), std::round(middle - size.y / 2)),
                ImGui::GetColorU32(ImGuiCol_WindowBg), text);
}

void drawChannelChoice(ImVec2 at, float chipWidth, std::uint32_t channel, std::string_view name,
                       const waveform_view::ColorChoice& color, bool dark, float right) {
  const waveform_view::SelectorButtonColors button = waveform_view::selectorButtonColors(color, dark);
  ImDrawList* draw = ImGui::GetWindowDrawList();
  const float height = ImGui::GetTextLineHeight();
  const std::string number = std::to_string(channel);
  const ImVec2 numberSize = ImGui::CalcTextSize(number.c_str());
  const float rounding = std::round(height * 0.3f);
  const float outline = (std::max)(1.0f, std::round(ImGui::GetFontSize() / kFontSizeBase));
  const ImVec2 max(at.x + chipWidth, at.y + height);
  draw->AddRectFilled(at, max, dimmedWhenDisabled(button.fill), rounding);
  if (button.outlined) {
    addEdgeCentredOutline(draw, at, max, dimmedWhenDisabled(button.outline), rounding, outline);
  }
  draw->AddText(ImVec2(at.x + std::round((chipWidth - numberSize.x) * 0.5f), at.y),
                dimmedWhenDisabled(button.selectedText), number.c_str());
  if (name.empty()) return;
  const ImVec2 nameAt(max.x + ImGui::GetStyle().ItemInnerSpacing.x, at.y);
  ImGui::RenderTextEllipsis(draw, nameAt, ImVec2(right, max.y), right, name.data(), name.data() + name.size(), nullptr);
}

}
