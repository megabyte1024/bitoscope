/*
 * SPDX-License-Identifier: MIT
 */

#include "recent_files.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <utility>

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
#endif

namespace bitoscope::gui_prefs {

using typed_text::pathOf;
using display_text::pathText;

namespace {

std::filesystem::path comparable(std::string_view utf8) {
  std::filesystem::path path = pathOf(utf8).lexically_normal();
  path.make_preferred();
  return path;
}

}

bool canNameFile(std::string_view path) {
  if (path.empty() || path.contains('\0')) return false;
#ifdef _WIN32
  return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(), static_cast<int>(path.size()), nullptr, 0) != 0;
#else
  return true;
#endif
}

bool sameFilePath(std::string_view a, std::string_view b) {
  const std::filesystem::path pa = comparable(a);
  const std::filesystem::path pb = comparable(b);
#ifdef _WIN32
  const std::wstring& wa = pa.native();
  const std::wstring& wb = pb.native();
  return CompareStringOrdinal(wa.c_str(), static_cast<int>(wa.size()), wb.c_str(), static_cast<int>(wb.size()),
                              TRUE) == CSTR_EQUAL;
#else
  return pa.native() == pb.native();
#endif
}

std::vector<std::string> withRecentFile(std::vector<std::string> list, std::string_view path) {
  if (path.empty()) {
    return list;
  }
  list = withoutRecentFile(std::move(list), path);
  list.insert(list.begin(), std::string(path));
  if (list.size() > kRecentFilesLimit) {
    list.resize(kRecentFilesLimit);
  }
  return list;
}

std::vector<std::string> withRecentFileReplacing(std::vector<std::string> list, std::string_view path,
                                                std::string_view replaced) {
  if (!replaced.empty()) list = withoutRecentFile(std::move(list), replaced);
  return withRecentFile(std::move(list), path);
}

std::vector<std::string> withoutRecentFile(std::vector<std::string> list, std::string_view path) {
  std::erase_if(list, [&](const std::string& entry) { return sameFilePath(entry, path); });
  return list;
}

std::vector<std::string> normalizedRecentFiles(std::vector<std::string> list) {
  std::vector<std::string> out;
  for (std::string& entry : list) {
    if (!canNameFile(entry)) {
      continue;
    }
    const bool repeat =
        std::any_of(out.begin(), out.end(), [&](const std::string& kept) { return sameFilePath(kept, entry); });
    if (!repeat) {
      out.push_back(std::move(entry));
    }
    if (out.size() == kRecentFilesLimit) {
      break;
    }
  }
  return out;
}

std::vector<RecentFileEntry> recentFileEntries(std::span<const std::string> list, const FileExists& exists) {
  std::vector<RecentFileEntry> out;
  out.reserve(list.size());
  for (const std::string& path : list) {
    out.push_back(RecentFileEntry{path, pathText(pathOf(path).filename()),
                                  exists ? exists(path) : true});
  }
  return out;
}

RecentChoice chooseRecentFile(std::vector<std::string>& list, std::string_view path, const FileExists& exists) {
  if (!exists || exists(path)) {
    return RecentChoice{RecentChoice::Action::Open, {}};
  }
  list = withoutRecentFile(std::move(list), path);
  return RecentChoice{RecentChoice::Action::RemovedMissing,
                      std::format("{} no longer exists; removed from recent files", path)};
}

}
