/*
 * SPDX-License-Identifier: MIT
 */

#include "clipboard_thread.h"

#include <pthread.h>
#include <signal.h>
#include <sys/eventfd.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <utility>

namespace bitoscope::gui::linux_platform {

ClipboardThread::ClipboardThread(std::unique_ptr<ClipboardConnection> connection,
                                 std::function<void(std::string)> note)
    : connection_(std::move(connection)),
      note_(std::move(note)),
      woken_(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) {
  thread_ = std::thread([this] { run(); });
}

ClipboardThread::~ClipboardThread() { handTextOverNowThatWindowIsGone(); }

void ClipboardThread::read(Answer answer) { ask({.written = std::nullopt, .answer = std::move(answer)}); }

void ClipboardThread::write(std::string text) { ask({.written = std::move(text), .answer = {}}); }

void ClipboardThread::ask(Job job) {
  {
    const std::lock_guard lock(mutex_);
    jobs_.push_back(std::move(job));
  }
  wake();
}

void ClipboardThread::wake() {
  const std::uint64_t one = 1;
  [[maybe_unused]] const ssize_t written = ::write(woken_.get(), &one, sizeof(one));
}

void ClipboardThread::handTextOverNowThatWindowIsGone() {
  if (!thread_.joinable()) return;
  {
    const std::lock_guard lock(mutex_);
    ends_ = true;
  }
  wake();
  thread_.join();
}

void ClipboardThread::lose(const std::string& why) {
  note_(std::format("Clipboard cannot be used: {}", why));
  connection_.reset();
}

void ClipboardThread::doJobs(std::vector<Job> jobs) {
  for (Job& job : jobs) {
    if (job.written) {
      if (connection_) connection_->write(std::move(*job.written));
    } else if (connection_) {
      connection_->read(std::move(job.answer));
    } else {
      job.answer(std::nullopt);
    }
  }
}

void ClipboardThread::run() {
  sigset_t all;
  sigfillset(&all);
  pthread_sigmask(SIG_BLOCK, &all, nullptr);

  if (const auto opened = connection_->open(); !opened) lose(opened.error());
  std::optional<std::chrono::steady_clock::time_point> last;
  std::vector<pollfd> waitFor;
  while (true) {
    std::vector<Job> jobs;
    bool ends = false;
    {
      const std::lock_guard lock(mutex_);
      jobs.swap(jobs_);
      ends = ends_;
    }
    doJobs(std::move(jobs));
    if (ends && !last) {
      last = std::chrono::steady_clock::now() + kClipboardHandOverLimit;
      if (connection_) connection_->startHandOver();
    }
    waitFor.assign(1, {.fd = woken_.get(), .events = POLLIN, .revents = 0});
    if (connection_) connection_->beforeWait(waitFor);
    int timeout = -1;
    if (last) {
      const auto left = std::chrono::ceil<std::chrono::milliseconds>(*last - std::chrono::steady_clock::now());
      if (!connection_ || connection_->handedOver() || left.count() <= 0) break;
      timeout = static_cast<int>(left.count());
    }
    if (poll(waitFor.data(), waitFor.size(), timeout) < 0) {
      std::ranges::for_each(waitFor, [](pollfd& each) { each.revents = 0; });
    }
    std::uint64_t count = 0;
    [[maybe_unused]] const ssize_t taken = ::read(woken_.get(), &count, sizeof(count));
    if (!connection_) continue;
    if (const auto goesOn = connection_->afterWait(std::span(waitFor).subspan(1)); !goesOn) lose(goesOn.error());
  }
  connection_.reset();
}

}
