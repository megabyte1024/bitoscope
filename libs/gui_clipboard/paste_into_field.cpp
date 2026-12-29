/*
 * SPDX-License-Identifier: MIT
 */

#include "paste_into_field.h"

#include <algorithm>
#include <utility>

#include <imgui_internal.h>

namespace bitoscope::gui_clipboard {

namespace {

bool userTypes() {
  if (!ImGui::GetIO().InputQueueCharacters.empty()) return true;
  for (int k = ImGuiKey_Keyboard_BEGIN; k < ImGuiKey_Keyboard_END; ++k) {
    const auto key = static_cast<ImGuiKey>(k);
    const bool startsPaste = key == ImGuiKey_V || key == ImGuiKey_Insert;
    if (!startsPaste && !ImGui::IsLRModKey(key) && ImGui::GetKeyData(key)->Down) return true;
  }
  return false;
}

}

PasteIntoField::PasteIntoField(SystemClipboard& clipboard, std::function<void()> wake)
    : clipboard_(clipboard), inbox_(std::make_shared<Inbox>()) {
  inbox_->wake = std::move(wake);
  ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
  platform.Platform_ClipboardUserData = this;
  platform.Platform_GetClipboardTextFn = [](ImGuiContext* context) {
    return static_cast<PasteIntoField*>(context->PlatformIO.Platform_ClipboardUserData)->textForField();
  };
  platform.Platform_SetClipboardTextFn = [](ImGuiContext* context, const char* text) {
    static_cast<PasteIntoField*>(context->PlatformIO.Platform_ClipboardUserData)->clipboard_.write(text);
  };
}

PasteIntoField::~PasteIntoField() {
  ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
  platform.Platform_ClipboardUserData = nullptr;
  platform.Platform_GetClipboardTextFn = nullptr;
  platform.Platform_SetClipboardTextFn = nullptr;
  const std::lock_guard lock(inbox_->mutex);
  inbox_->wake = {};
}

const char* PasteIntoField::textForField() {
  if (keysOfUser_ && arrived_) return arrived_->c_str();
  field_ = ImGui::GetActiveID();
  unsigned question = 0;
  {
    const std::lock_guard lock(inbox_->mutex);
    question = ++inbox_->question;
    inbox_->text.reset();
  }
  arrived_.reset();
  clipboard_.read([inbox = inbox_, question](std::optional<std::string> text) {
    const std::lock_guard lock(inbox->mutex);
    if (question != inbox->question || !text) return;
    inbox->text = std::move(text);
    if (inbox->wake) inbox->wake();
  });
  return nullptr;
}

void PasteIntoField::setMods(ImGuiKeyChord mods) {
  ImGuiIO& io = ImGui::GetIO();
  for (const ImGuiKey mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super}) {
    ImGui::GetKeyData(mod)->Down = (mods & mod) != 0;
  }
  io.KeyMods = mods;
  io.KeyCtrl = (mods & ImGuiMod_Ctrl) != 0;
  io.KeyShift = (mods & ImGuiMod_Shift) != 0;
  io.KeyAlt = (mods & ImGuiMod_Alt) != 0;
  io.KeySuper = (mods & ImGuiMod_Super) != 0;
}

void PasteIntoField::frameBegun() {
  {
    const std::lock_guard lock(inbox_->mutex);
    if (inbox_->text) arrived_ = std::exchange(inbox_->text, std::nullopt);
  }
  if (!arrived_) return;
  if (ImGui::GetActiveID() != field_) {
    arrived_.reset();
    return;
  }
  const bool keysOfUserWouldCountAsCtrlKeys = userTypes();
  if (keysOfUserWouldCountAsCtrlKeys) return;
  ImGuiIO& io = ImGui::GetIO();
  Keys& before = keysOfUser_.emplace();
  std::ranges::copy(io.KeysData, before.data.begin());
  before.mods = io.KeyMods;
  setMods(ImGuiMod_Ctrl);
  ImGuiKeyData* const v = ImGui::GetKeyData(ImGuiKey_V);
  v->Down = true;
  v->DownDuration = 0.0f;
}

void PasteIntoField::frameDrawn() {
  if (!keysOfUser_) return;
  std::ranges::copy(keysOfUser_->data, ImGui::GetIO().KeysData);
  setMods(keysOfUser_->mods);
  keysOfUser_.reset();
  arrived_.reset();
}

}
