/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "gui_event_queue.h"

namespace bitoscope::gui_file_work {

class FileWorker {
 public:
  using Then = std::function<void()>;
  using Work = std::function<Then()>;
  using Failed = std::function<void(const std::string& why)>;
  using AnyFailed = std::function<void(std::string_view name, const std::string& why)>;

  FileWorker(gui_events::GuiEventQueue& queue, AnyFailed anyFailed);
  ~FileWorker();
  FileWorker(const FileWorker&) = delete;
  FileWorker& operator=(const FileWorker&) = delete;

  void read(Work work, Failed failed = {});
  void write(std::string name, Work work, Failed failed = {});
  void lookBeforeWriting(std::string name, Work work, Failed failed = {});
  void writeNewest(std::string name, Work work, Failed failed = {});

  void giveUpWrites();

  std::vector<std::string> writes() const;
  bool reads() const;

 private:
  struct Shared;
  struct Task {
    Work work;
    Failed failed;
    Then answer() const;
  };
  struct Job {
    std::string name;
    bool writes = false;
    bool givenUp = false;
    bool onlyNewest = false;
    std::optional<Task> next;
    std::shared_ptr<std::atomic<bool>> ended;
    std::thread thread;
  };

  Task taskOf(std::string_view name, Work work, Failed failed) const;
  void start(Job& job, Task task);
  void finished(std::list<Job>::iterator job, const Then& then);

  AnyFailed anyFailed_;
  std::shared_ptr<Shared> shared_;
  std::list<Job> jobs_;
};

}
