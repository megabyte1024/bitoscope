/*
 * SPDX-License-Identifier: MIT
 */

#include "file_dialogs.h"

#include <dialog_folder.h>

#include <algorithm>
#include <system_error>
#include <utility>

#include "path_text.h"

namespace bitoscope::gui {

void FileDialogs::ask(Request request) {
  const bool asksAgain = !request.onlyOnceAs.empty() && std::ranges::any_of(waiting_, [&request](const Waiting& other) {
    return other.request.onlyOnceAs == request.onlyOnceAs;
  });
  if (!asksAgain) waiting_.push_back({.request = std::move(request), .number = ++asked_});
}

void FileDialogs::dropSavesOf(gui_session::SessionId id) {
  std::erase_if(waiting_, [id](const Waiting& dialog) { return dialog.request.savesCaptureOf == id; });
}

void FileDialogs::lookForFolder(Waiting& dialog) {
  dialog.askedAt = std::chrono::steady_clock::now();
  dialog.wanted = dialog.request.folder();
  files_.read([this, number = dialog.number, make = dialog.request.makeFolder,
               folder = dialog.wanted]() -> gui_file_work::FileWorker::Then {
    std::error_code error;
    if (make) std::filesystem::create_directories(folder, error);
    const bool there = !folder.empty() && std::filesystem::is_directory(folder, error);
    return [this, number, found = there ? folder : std::filesystem::path()] { folderFound(number, found); };
  }, [this, number = dialog.number](const std::string&) { folderFound(number, {}); });
}

void FileDialogs::folderFound(std::uint64_t number, const std::filesystem::path& folder) {
  const auto dialog = std::ranges::find(waiting_, number, &Waiting::number);
  if (dialog != waiting_.end()) dialog->folder = folder;
}

bool FileDialogs::showNext() {
  if (waiting_.empty()) return false;
  Waiting& first = waiting_.front();
  if (!first.askedAt) lookForFolder(first);
  const auto waited = std::chrono::steady_clock::now() - *first.askedAt;
  const std::optional<std::filesystem::path> folder =
    gui_file_work::dialogFolder(first.folder, std::chrono::floor<std::chrono::milliseconds>(waited));
  if (!folder) return false;
  if (!first.folder) {
    logger_.logf(log::LogLevel::warning, "file", "{} does not answer: file dialog starts in other folder",
                 display_text::pathText(first.wanted));
  }
  const Request request = std::move(first.request);
  waiting_.erase(waiting_.begin());
  request.show(*folder);
  return true;
}

}
