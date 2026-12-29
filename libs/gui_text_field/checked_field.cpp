/*
 * SPDX-License-Identifier: MIT
 */

#include "checked_field.h"

#include <algorithm>
#include <utility>

#include "text_field.h"

namespace bitoscope::gui_text_field {

RefusedLook::RefusedLook(bool refused, const ImVec4& color) : refused_(refused) {
  if (!refused_) return;
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::PushStyleColor(ImGuiCol_Border, color);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, (std::max)(1.0f, ImGui::GetStyle().FrameBorderSize));
}

RefusedLook::~RefusedLook() {
  if (!refused_) return;
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
}

void CheckedField::draw(const char* label, std::string_view value, const ImVec4& refusedColor, const Take& take,
                        ImGuiInputTextFlags flags, const char* hint) {
  if (value != valueInForce_) refusal_.clear();
  valueInForce_ = value;
  if (!editing() && refusal_.empty()) {
    const std::size_t length = (std::min)(value.size(), text_.size() - 1);
    std::copy_n(value.begin(), length, text_.begin());
    text_[length] = '\0';
  }

  Commit commit = Commit::None;
  {
    const RefusedLook look(!refusal_.empty(), refusedColor);
    commit = committedInputText(label, text_.data(), text_.size(), flags, hint);
  }
  const ImGuiID id = ImGui::GetItemID();
  if (ImGui::IsItemActive()) {
    editedBy_ = id;
  } else if (editedBy_ == id) {
    editedBy_ = 0;
  }

  if (commit != Commit::None) {
    const auto taken = take(text_.data());
    refusal_ = taken ? std::string() : taken.error();
  } else if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    refusal_.clear();
  }
}

}
