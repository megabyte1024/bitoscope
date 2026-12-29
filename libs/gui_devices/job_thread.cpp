/*
 * SPDX-License-Identifier: MIT
 */

#include "job_thread.h"

#include <utility>

namespace bitoscope::gui_devices {

JobThread::JobThread(Job lastJob) : lastJob_(std::move(lastJob)), thread_([this] { run(); }) {}

JobThread::~JobThread() {
  end();
  join();
}

void JobThread::post(Job job) {
  {
    std::lock_guard lock(mutex_);
    if (ending_) return;
    jobs_.push_back(std::move(job));
  }
  wake_.notify_one();
}

void JobThread::end() {
  {
    std::lock_guard lock(mutex_);
    ending_ = true;
  }
  wake_.notify_all();
}

void JobThread::join() {
  if (thread_.joinable()) thread_.join();
}

void JobThread::waitIdle() {
  std::unique_lock lock(mutex_);
  idle_.wait(lock, [this] { return jobs_.empty() && !running_; });
}

void JobThread::run() {
  std::unique_lock lock(mutex_);
  for (;;) {
    wake_.wait(lock, [this] { return ending_ || !jobs_.empty(); });
    if (ending_) break;
    {
      const Job job = std::move(jobs_.front());
      jobs_.pop_front();
      running_ = true;
      lock.unlock();
      job();
    }
    lock.lock();
    running_ = false;
    idle_.notify_all();
  }
  std::deque<Job> dropped;
  dropped.swap(jobs_);
  idle_.notify_all();
  lock.unlock();
  dropped.clear();
  if (lastJob_) lastJob_();
}

}
