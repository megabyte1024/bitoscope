/*
 * SPDX-License-Identifier: MIT
 */

#include "settings_directory.h"

#include <cstdlib>

#include "path_text.h"
#include "typed_path.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace bitoscope::program_config {

using typed_text::pathOf;
using display_text::pathText;

namespace {

std::optional<std::string> environmentValue(const char* name) {
#ifdef _MSC_VER
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) return std::nullopt;
  std::string out(value);
  std::free(value);
  return out;
#else
  const char* value = std::getenv(name);
  if (value == nullptr) return std::nullopt;
  return std::string(value);
#endif
}

bool isAbsolutePosix(const std::optional<std::string>& path) {
  return path && !path->empty() && path->front() == '/';
}

}

std::filesystem::path settingsDirectory(const SettingsFacts& facts) {
  switch (facts.platform) {
    case Platform::windows:
      if (!facts.roamingAppData || facts.roamingAppData->empty()) return {};
      return pathOf(*facts.roamingAppData) / "bitoscope";
    case Platform::linuxXdg:
      if (isAbsolutePosix(facts.xdgConfigHome)) return pathOf(*facts.xdgConfigHome) / "bitoscope";
      if (isAbsolutePosix(facts.home)) return pathOf(*facts.home) / ".config" / "bitoscope";
      return {};
    case Platform::macos:
      return {};
  }
  return {};
}

SettingsFacts systemSettingsFacts() {
  SettingsFacts facts;
#if defined(_WIN32)
  facts.platform = Platform::windows;
  PWSTR folder = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DONT_VERIFY, nullptr, &folder))) {
    facts.roamingAppData = pathText(folder);
  }
  CoTaskMemFree(folder);
#elif defined(__APPLE__)
  facts.platform = Platform::macos;
  facts.home = environmentValue("HOME");
#else
  facts.platform = Platform::linuxXdg;
  facts.xdgConfigHome = environmentValue("XDG_CONFIG_HOME");
  facts.home = environmentValue("HOME");
#endif
  return facts;
}

}
