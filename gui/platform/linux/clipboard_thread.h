/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <poll.h>

#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <system_clipboard.h>

#include "unique_fd.h"

namespace bitoscope::gui::linux_platform {

class ClipboardConnection {
 public:
  using Answer = gui_clipboard::SystemClipboard::Answer;

  virtual ~ClipboardConnection() = default;

  virtual std::expected<void, std::string> open() = 0;
  virtual void read(Answer answer) = 0;
  virtual void write(std::string text) = 0;
  virtual void beforeWait(std::vector<pollfd>& waitFor) = 0;
  virtual std::expected<void, std::string> afterWait(std::span<const pollfd> waited) = 0;
  virtual void startHandOver() {}
  virtual bool handedOver() { return true; }
};

inline constexpr std::chrono::milliseconds kClipboardHandOverLimit{1000};

class ClipboardThread final : public gui_clipboard::SystemClipboard {
 public:
  ClipboardThread(std::unique_ptr<ClipboardConnection> connection, std::function<void(std::string)> note);
  ~ClipboardThread() override;
  ClipboardThread(const ClipboardThread&) = delete;
  ClipboardThread& operator=(const ClipboardThread&) = delete;

  void read(Answer answer) override;
  void write(std::string text) override;
  void handTextOverNowThatWindowIsGone();

 private:
  struct Job {
    std::optional<std::string> written;
    Answer answer;
  };

  void ask(Job job);
  void wake();
  void run();
  void doJobs(std::vector<Job> jobs);
  void lose(const std::string& why);

  std::unique_ptr<ClipboardConnection> connection_;
  std::function<void(std::string)> note_;
  UniqueFd woken_;
  std::mutex mutex_;
  std::vector<Job> jobs_;
  bool ends_ = false;
  std::thread thread_;
};

}
