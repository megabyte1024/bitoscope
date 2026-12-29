/*
 * SPDX-License-Identifier: MIT
 */

#include "files_not_opened.h"

#include <algorithm>
#include <utility>

#include "recent_files.h"

namespace bitoscope::gui_prefs {

std::vector<FileNotOpened>::iterator FilesNotOpened::find(std::string_view path) {
  return std::ranges::find_if(files_, [&](const FileNotOpened& file) { return sameFilePath(file.path, path); });
}

void FilesNotOpened::failed(std::string_view path, std::string reason) {
  if (const auto known = find(path); known != files_.end()) {
    known->reason = std::move(reason);
    known->tryingAgain = false;
  } else {
    files_.push_back({std::string(path), std::move(reason)});
  }
  windowWanted_ = true;
}

void FilesNotOpened::tryAgain(std::string_view path) {
  if (const auto known = find(path); known != files_.end()) known->tryingAgain = true;
}

void FilesNotOpened::dropped(std::string_view path) {
  if (const auto known = find(path); known != files_.end()) files_.erase(known);
}

std::vector<std::string> FilesNotOpened::keptForNextStart() const {
  std::vector<std::string> out;
  for (const FileNotOpened& file : files_) out.push_back(file.path);
  return out;
}

}
