/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <device_catalog.h>
#include <gui_decoders.h>

#include <functional>

namespace bitoscope::gui {

class HelpWindows {
 public:
  void openAbout();
  void openKeyboardShortcuts();

  bool draw(const gui_devices::DeviceCatalog& devices, const gui_decode::DecoderCatalog& decoders,
            const std::function<void()>& drawQuestions);

 private:
  bool drawAbout(const gui_devices::DeviceCatalog& devices, const gui_decode::DecoderCatalog& decoders,
                 const std::function<void()>& drawQuestions);
  bool drawKeyboardShortcuts(const std::function<void()>& drawQuestions);

  bool showAbout_ = false;
  bool showKeyboardShortcuts_ = false;
};

}
