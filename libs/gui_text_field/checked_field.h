/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <expected>
#include <functional>
#include <string>
#include <string_view>

#include <imgui.h>

namespace bitoscope::gui_text_field {

class RefusedLook {
 public:
  RefusedLook(bool refused, const ImVec4& color);
  ~RefusedLook();
  RefusedLook(const RefusedLook&) = delete;
  RefusedLook& operator=(const RefusedLook&) = delete;

 private:
  bool refused_;
};

class CheckedField {
 public:
  using Take = std::function<std::expected<void, std::string>(std::string_view)>;

  void draw(const char* label, std::string_view value, const ImVec4& refusedColor, const Take& take,
            ImGuiInputTextFlags flags = ImGuiInputTextFlags_AutoSelectAll, const char* hint = "");

  void forgetRefusal() { refusal_.clear(); }

  bool editing() const { return editedBy_ != 0; }
  const std::string& refusal() const { return refusal_; }
  const char* text() const { return text_.data(); }

 private:
  std::array<char, 96> text_{};
  ImGuiID editedBy_ = 0;
  std::string refusal_;
  std::string valueInForce_;
};

}
