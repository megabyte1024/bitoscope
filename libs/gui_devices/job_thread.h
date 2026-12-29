/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace bitoscope::gui_devices {

class JobThread {
 public:
  using Job = std::function<void()>;

  explicit JobThread(Job lastJob = {});
  ~JobThread();
  JobThread(const JobThread&) = delete;
  JobThread& operator=(const JobThread&) = delete;

  void post(Job job);
  void end();
  void join();

  void waitIdle();

 private:
  void run();

  const Job lastJob_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable idle_;
  std::deque<Job> jobs_;
  bool running_ = false;
  bool ending_ = false;
  std::thread thread_;
};

}
