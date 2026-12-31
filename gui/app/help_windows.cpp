/*
 * SPDX-License-Identifier: MIT
 */

#include "help_windows.h"

#include <imgui.h>

#include <driver_version.h>
#include <popup.h>
#include <version_format.h>

#include <array>
#include <string>

#include "tr.h"
#include "window_style.h"

namespace bitoscope::gui {

namespace {

struct ShortcutRow {
  const char* shortcut;
  const char* action;
};

void versionRow(const std::string& name, const std::string& version) {
  ImGui::BulletText("%s", name.c_str());
  ImGui::SameLine();
  ImGui::TextDisabled("%s", version.empty() ? tr("no version given") : version.c_str());
}

void drawDrivers(const gui_devices::DeviceCatalog& devices) {
  ImGui::SeparatorText(tr("Drivers"));
  if (!devices.driversKnown()) {
    ImGui::TextDisabled("%s", tr("Looking for drivers..."));
  } else if (devices.drivers().empty()) {
    ImGui::TextDisabled("%s", tr("No driver found"));
  }
  for (const gui_devices::DriverVersionRow& row : gui_devices::driverVersionRows(devices)) {
    versionRow(row.name, row.version);
  }
}

void drawDecoderPlugins(const gui_decode::DecoderCatalog& decoders) {
  ImGui::SeparatorText(tr("Decoder plugins"));
  if (!decoders.complete) {
    ImGui::TextDisabled("%s", tr("Decoders are starting"));
  } else if (decoders.plugins.empty()) {
    ImGui::TextDisabled("%s", tr("No decoder plugin found"));
  }
  for (const gui_decode::DecoderPluginVersionRow& plugin : decoders.plugins) {
    versionRow(plugin.plugin, plugin.version);
    ImGui::Indent();
    for (const gui_decode::DecoderVersionRow& decoder : plugin.decoders) {
      versionRow(decoder.decoder, decoder.version);
    }
    ImGui::Unindent();
  }
}

void drawThirdPartySoftware() {
  ImGui::Spacing();
  ImGui::SeparatorText(tr("Third-party software"));
  const auto entry = [](const char* name, const char* license, const char* notice) {
    ImGui::BulletText("%s", name);
    ImGui::Indent();
    ImGui::TextDisabled("%s", license);
    ImGui::TextUnformatted(notice);
    ImGui::Unindent();
  };
  entry("Dear ImGui", "MIT License", "Copyright (c) 2014-2026 Omar Cornut");
  entry("plutovg", "MIT License", "Copyright (c) 2020-2026 Samuel Ugochukwu");
  entry("plutosvg", "MIT License", "Copyright (c) 2020-2026 Samuel Ugochukwu");
  entry("nlohmann/json", "MIT License", "Copyright (c) 2013-2025 Niels Lohmann");
  entry("Cap'n Proto", "MIT License",
        "Copyright (c) 2013-2017 Sandstorm Development Group, Inc.; Cloudflare, Inc.; "
        "and other contributors");
  entry("HDF5", "BSD 3-Clause License",
        "Copyright 2006 by The HDF Group. "
        "Copyright 1998-2006 by The Board of Trustees of the University of Illinois.");
  entry("zlib", "zlib License", "Copyright (C) 1995-2026 Jean-loup Gailly and Mark Adler");
  entry("LZ4", "BSD 2-Clause License", "Copyright (c) 2011-2020, Yann Collet");
  entry("Zstandard", "BSD 3-Clause License", "Copyright (c) Meta Platforms, Inc. and affiliates. All rights reserved.");
  entry("LuaJIT", "MIT License",
        "Copyright (C) 2005-2026 Mike Pall. "
        "Includes code from Lua 5.1/5.2, Copyright (C) 1994-2012 Lua.org, PUC-Rio.");
  entry("GLFW (Linux)", "zlib License",
        "Copyright (c) 2002-2006 Marcus Geelnard, Copyright (c) 2006-2019 Camilla L\xC3\xB6" "wy");
  entry("Google Sans Flex", "SIL Open Font License 1.1",
        "Copyright 2022 The Google Sans Flex Project Authors "
        "(github.com/googlefonts/googlesans-flex)");
  entry("FreeType (in plutovg)", "FreeType License",
        "Portions of this software are copyright (c) 1996-2020 The FreeType Project "
        "(www.freetype.org). All rights reserved.");
}

}

void HelpWindows::openAbout() {
  showAbout_ = true;
  gui_popup::open("about");
}

void HelpWindows::openKeyboardShortcuts() {
  showKeyboardShortcuts_ = true;
  gui_popup::open("keyboard_shortcuts");
}

bool HelpWindows::draw(const gui_devices::DeviceCatalog& devices, const gui_decode::DecoderCatalog& decoders,
                       const std::function<void()>& drawQuestions) {
  return drawAbout(devices, decoders, drawQuestions) || drawKeyboardShortcuts(drawQuestions);
}

bool HelpWindows::drawAbout(const gui_devices::DeviceCatalog& devices, const gui_decode::DecoderCatalog& decoders,
                            const std::function<void()>& drawQuestions) {
  const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
  const std::string title = withId(tr("About bitoscope"), "about");
  const bool open = gui_popup::beginModal("about", title.c_str(), &showAbout_, flags);
  if (open) {
    ImGui::PushFont(nullptr, kFontSizeBase * 1.6f);
    ImGui::TextUnformatted("bitoscope");
    ImGui::PopFont();
    ImGui::TextUnformatted(trf("Version {}", gui_format::currentVersionString()).c_str());
    ImGui::TextUnformatted(tr("Logic analyzer software: capture, view and save logic signals."));
    ImGui::Spacing();
    drawDrivers(devices);
    drawDecoderPlugins(decoders);
    drawThirdPartySoftware();
    ImGui::Spacing();
    ImGui::TextDisabled("%s", trf("Dear ImGui {}", ImGui::GetVersion()).c_str());
    drawQuestions();
    ImGui::EndPopup();
  }
  return open;
}

bool HelpWindows::drawKeyboardShortcuts(const std::function<void()>& drawQuestions) {
  const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
  const std::string title = withId(tr("Keyboard shortcuts"), "keyboard_shortcuts");
  const bool open = gui_popup::beginModal("keyboard_shortcuts", title.c_str(), &showKeyboardShortcuts_, flags);
  if (open) {
    if (ImGui::BeginTable("shortcuts", 2, ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupColumn(tr("Shortcut"));
      ImGui::TableSetupColumn(tr("Action"));
      ImGui::TableHeadersRow();
      const std::array<ShortcutRow, 13> rows{{
        {"F11", tr("Full screen")},
        {"Ctrl+F", tr("Find bytes")},
        {"F3", tr("Next match")},
        {"Shift+F3", tr("Previous match")},
        {"F4", tr("Next trigger match")},
        {"Shift+F4", tr("Previous trigger match")},
        {"Ctrl+=", tr("Zoom in")},
        {"Ctrl+-", tr("Zoom out")},
        {"Ctrl+NumPad0", tr("Reset zoom")},
        {"Delete", tr("Delete selected marker or trigger step")},
        {"Ctrl+Up, Ctrl+Down", tr("Move selected trigger step")},
        {"Ctrl+Left, Ctrl+Right", tr("Move trigger step in its timing diagram")},
        {"Escape", tr("Clear selected marker")},
      }};
      for (const ShortcutRow& row : rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.shortcut);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.action);
      }
      ImGui::EndTable();
    }
    drawQuestions();
    ImGui::EndPopup();
  }
  return open;
}

}
