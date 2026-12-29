/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace bitoscope::gui_trigger {

uint64_t nextCaptureWorkNumber();

template <typename Outcome>
class CaptureWorker {
 public:
  using Work = std::function<Outcome(const std::stop_token& stop)>;

  explicit CaptureWorker(std::function<void(uint64_t work)> released = {}, std::function<void()> threadStart = {})
      : released_(std::move(released)), threadStart_(std::move(threadStart)) {}

  ~CaptureWorker() {
    workStop_.request_stop();
    if (thread_.joinable()) {
      thread_.request_stop();
      thread_.join();
    }
  }

  CaptureWorker(const CaptureWorker&) = delete;
  CaptureWorker& operator=(const CaptureWorker&) = delete;

  void start(Work work) {
    stop();
    workStop_ = std::stop_source();
    wanted_ = nextCaptureWorkNumber();
    {
      const std::lock_guard lock(mutex_);
      waiting_ = Job{wanted_, std::move(work), workStop_.get_token()};
    }
    if (!thread_.joinable()) thread_ = std::jthread([this](std::stop_token stop) { run(std::move(stop)); });
    ready_.notify_one();
  }

  void stop() {
    workStop_.request_stop();
    wanted_ = 0;
    std::optional<Job> never;
    {
      const std::lock_guard lock(mutex_);
      never = std::exchange(waiting_, std::nullopt);
    }
    if (!never) return;
    const uint64_t number = never->number;
    never.reset();
    if (released_) released_(number);
  }

  std::optional<Outcome> take() {
    std::optional<Done> done;
    {
      const std::lock_guard lock(mutex_);
      done = std::exchange(done_, std::nullopt);
    }
    if (!done || done->number != wanted_) return std::nullopt;
    return std::move(done->outcome);
  }

  std::vector<uint64_t> holding() const {
    std::vector<uint64_t> numbers;
    const std::lock_guard lock(mutex_);
    if (running_) numbers.push_back(*running_);
    if (waiting_) numbers.push_back(waiting_->number);
    return numbers;
  }

 private:
  struct Job {
    uint64_t number = 0;
    Work work;
    std::stop_token stop;
  };
  struct Done {
    uint64_t number = 0;
    Outcome outcome;
  };

  void run(std::stop_token threadStop) {
    if (threadStart_) threadStart_();
    while (true) {
      std::optional<Job> job;
      {
        std::unique_lock lock(mutex_);
        if (!ready_.wait(lock, threadStop, [this] { return waiting_.has_value(); })) return;
        job = std::exchange(waiting_, std::nullopt);
        running_ = job->number;
      }
      const uint64_t number = job->number;
      Outcome outcome = job->work(job->stop);
      job.reset();
      std::optional<Done> freedAfterUnlock;
      {
        const std::lock_guard lock(mutex_);
        running_.reset();
        freedAfterUnlock = std::exchange(done_, Done{number, std::move(outcome)});
      }
      freedAfterUnlock.reset();
      if (released_) released_(number);
    }
  }

  std::function<void(uint64_t)> released_;
  std::function<void()> threadStart_;
  uint64_t wanted_ = 0;
  std::stop_source workStop_;

  mutable std::mutex mutex_;
  std::condition_variable_any ready_;
  std::optional<Job> waiting_;
  std::optional<Done> done_;
  std::optional<uint64_t> running_;
  std::jthread thread_;
};

}
