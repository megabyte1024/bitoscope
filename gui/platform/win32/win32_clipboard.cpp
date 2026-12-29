/*
 * SPDX-License-Identifier: MIT
 */

#include "win32_clipboard.h"

#include <windows.h>

#include <chrono>
#include <cstddef>
#include <cwchar>
#include <functional>
#include <optional>
#include <thread>
#include <utility>

namespace bitoscope::gui::win32 {

namespace {

constexpr std::chrono::milliseconds kEndLimit{1000};
constexpr std::chrono::milliseconds kOpenLimit{800};
constexpr std::chrono::milliseconds kBetweenTries{10};
static_assert(kOpenLimit < kEndLimit);

bool openWithinLimit() {
  const auto end = std::chrono::steady_clock::now() + kOpenLimit;
  while (OpenClipboard(nullptr) == FALSE) {
    if (std::chrono::steady_clock::now() >= end) {
      return false;
    }
    std::this_thread::sleep_for(kBetweenTries);
  }
  return true;
}

class OpenedClipboard {
 public:
  OpenedClipboard() : open_(openWithinLimit()) {}
  ~OpenedClipboard() {
    if (open_) {
      CloseClipboard();
    }
  }
  OpenedClipboard(const OpenedClipboard&) = delete;
  OpenedClipboard& operator=(const OpenedClipboard&) = delete;

  explicit operator bool() const { return open_; }

 private:
  bool open_;
};

std::optional<std::string> readText() {
  const OpenedClipboard clipboard;
  if (!clipboard) {
    return std::nullopt;
  }
  const HANDLE handle = GetClipboardData(CF_UNICODETEXT);
  const auto* const wide = handle != nullptr ? static_cast<const wchar_t*>(GlobalLock(handle)) : nullptr;
  if (wide == nullptr) {
    return std::nullopt;
  }
  const std::size_t held = GlobalSize(handle) / sizeof(wchar_t);
  const std::size_t most = held < gui_clipboard::kLongestPaste ? held : gui_clipboard::kLongestPaste;
  const int length = static_cast<int>(wcsnlen(wide, most));
  std::string text(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr)),
                   '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide, length, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
  GlobalUnlock(handle);
  return text;
}

void writeText(const std::string& text) {
  const OpenedClipboard clipboard;
  if (!clipboard) {
    return;
  }
  const int bytes = static_cast<int>(text.size() + 1);
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), bytes, nullptr, 0);
  const HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(length) * sizeof(wchar_t));
  if (handle == nullptr) {
    return;
  }
  auto* const wide = static_cast<wchar_t*>(GlobalLock(handle));
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), bytes, wide, length);
  GlobalUnlock(handle);
  EmptyClipboard();
  if (SetClipboardData(CF_UNICODETEXT, handle) == nullptr) {
    GlobalFree(handle);
  }
}

void runOnThreadThatOtherProgramMayHoldForEver(std::function<void()> work) { std::thread(std::move(work)).detach(); }

}

Win32Clipboard::Win32Clipboard() : jobs_(std::make_shared<Jobs>()) {
  runOnThreadThatOtherProgramMayHoldForEver([jobs = jobs_] { run(*jobs); });
}

Win32Clipboard::~Win32Clipboard() { end(); }

void Win32Clipboard::read(Answer answer) {
  add([answer = std::move(answer)] { answer(readText()); });
}

void Win32Clipboard::write(std::string text) {
  add([text = std::move(text)] { writeText(text); });
}

void Win32Clipboard::add(std::function<void()> job) {
  {
    const std::lock_guard lock(jobs_->mutex);
    jobs_->waiting.push_back(std::move(job));
  }
  jobs_->changed.notify_all();
}

void Win32Clipboard::end() {
  std::unique_lock lock(jobs_->mutex);
  jobs_->ends = true;
  jobs_->changed.notify_all();
  jobs_->changed.wait_for(lock, kEndLimit, [this] { return jobs_->waiting.empty() && !jobs_->busy; });
}

void Win32Clipboard::run(Jobs& jobs) {
  std::unique_lock lock(jobs.mutex);
  while (true) {
    jobs.changed.wait(lock, [&] { return jobs.ends || !jobs.waiting.empty(); });
    if (jobs.waiting.empty()) {
      return;
    }
    const std::function<void()> job = std::move(jobs.waiting.front());
    jobs.waiting.pop_front();
    jobs.busy = true;
    lock.unlock();
    job();
    lock.lock();
    jobs.busy = false;
    jobs.changed.notify_all();
  }
}

}
