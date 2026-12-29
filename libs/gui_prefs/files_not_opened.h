/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bitoscope::gui_prefs {

struct FileNotOpened {
  std::string path;
  std::string reason;
  bool tryingAgain = false;
  bool operator==(const FileNotOpened&) const = default;
};

class FilesNotOpened {
 public:
  void failed(std::string_view path, std::string reason);
  void tryAgain(std::string_view path);
  void dropped(std::string_view path);
  void windowClosed() { windowWanted_ = false; }

  std::span<const FileNotOpened> files() const { return files_; }
  std::vector<std::string> keptForNextStart() const;
  bool windowWanted() const { return windowWanted_ && !files_.empty(); }

 private:
  std::vector<FileNotOpened>::iterator find(std::string_view path);

  std::vector<FileNotOpened> files_;
  bool windowWanted_ = false;
};

}
