/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <file_worker.h>
#include <logger.h>
#include <session_list.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitoscope::gui {

class FileDialogs {
 public:
  struct Request {
    std::string onlyOnceAs{};
    std::optional<gui_session::SessionId> savesCaptureOf{};
    std::function<std::filesystem::path()> folder;
    bool makeFolder = false;
    std::function<void(const std::filesystem::path& folder)> show;
  };

  FileDialogs(gui_file_work::FileWorker& files, log::Logger& logger) : files_(files), logger_(logger) {}
  FileDialogs(const FileDialogs&) = delete;
  FileDialogs& operator=(const FileDialogs&) = delete;

  void ask(Request request);
  bool showNext();
  bool waiting() const { return !waiting_.empty(); }

  void dropSavesOf(gui_session::SessionId id);
  void drop() { waiting_.clear(); }

 private:
  struct Waiting {
    Request request;
    std::uint64_t number = 0;
    std::filesystem::path wanted{};
    std::optional<std::chrono::steady_clock::time_point> askedAt{};
    std::optional<std::filesystem::path> folder{};
  };

  void lookForFolder(Waiting& dialog);
  void folderFound(std::uint64_t number, const std::filesystem::path& folder);

  gui_file_work::FileWorker& files_;
  log::Logger& logger_;
  std::vector<Waiting> waiting_;
  std::uint64_t asked_ = 0;
};

}
