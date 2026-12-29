/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include <imgui.h>

#include "system_clipboard.h"

namespace bitoscope::gui_clipboard {

class PasteIntoField {
 public:
  PasteIntoField(SystemClipboard& clipboard, std::function<void()> wake);
  ~PasteIntoField();
  PasteIntoField(const PasteIntoField&) = delete;
  PasteIntoField& operator=(const PasteIntoField&) = delete;

  void frameBegun();
  void frameDrawn();

 private:
  struct Inbox {
    std::mutex mutex;
    unsigned question = 0;
    std::optional<std::string> text;
    std::function<void()> wake;
  };
  struct Keys {
    std::array<ImGuiKeyData, ImGuiKey_NamedKey_COUNT> data;
    ImGuiKeyChord mods = 0;
  };

  const char* textForField();
  void setMods(ImGuiKeyChord mods);

  SystemClipboard& clipboard_;
  std::shared_ptr<Inbox> inbox_;
  ImGuiID field_ = 0;
  std::optional<std::string> arrived_;
  std::optional<Keys> keysOfUser_;
};

}
