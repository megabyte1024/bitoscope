/*
 * SPDX-License-Identifier: MIT
 */

#include "file_worker.h"

#include "failure_as_error.h"
#include "unfinished_write.h"
#include "wait_guard.h"

#include <algorithm>
#include <atomic>
#include <expected>
#include <mutex>
#include <utility>

namespace bitoscope::gui_file_work {

struct FileWorker::Shared {
  std::mutex mutex;
  gui_events::GuiEventQueue* queue = nullptr;
};

FileWorker::FileWorker(gui_events::GuiEventQueue& queue, AnyFailed anyFailed)
    : anyFailed_(std::move(anyFailed)), shared_(std::make_shared<Shared>()) {
  shared_->queue = &queue;
}

FileWorker::~FileWorker() {
  {
    const std::lock_guard lock(shared_->mutex);
    shared_->queue = nullptr;
  }
  for (Job& job : jobs_) {
    const bool mayWaitForDiskForEver = !job.writes || job.givenUp;
    if (mayWaitForDiskForEver) {
      job.thread.detach();
      continue;
    }
    if (!*job.ended || job.next) wait_guard::mayWait("FileWorker::~FileWorker");
    job.thread.join();
    if (job.next) (void)job.next->answer();
  }
}

FileWorker::Then FileWorker::Task::answer() const {
  auto then = gui_events::failureAsError([this] { return std::expected<Then, std::string>(work()); });
  if (then) return std::move(*then);
  return [failed = failed, why = std::move(then.error())] { failed(why); };
}

FileWorker::Task FileWorker::taskOf(std::string_view name, Work work, Failed failed) const {
  if (!failed) failed = [this, name = std::string(name)](const std::string& why) { anyFailed_(name, why); };
  return {std::move(work), std::move(failed)};
}

void FileWorker::read(Work work, Failed failed) {
  start(jobs_.emplace_back(), taskOf({}, std::move(work), std::move(failed)));
}

void FileWorker::lookBeforeWriting(std::string name, Work work, Failed failed) {
  write(std::move(name), std::move(work), std::move(failed));
}

void FileWorker::write(std::string name, Work work, Failed failed) {
  Task task = taskOf(name, std::move(work), std::move(failed));
  Job& job = jobs_.emplace_back();
  job.name = std::move(name);
  job.writes = true;
  start(job, std::move(task));
}

void FileWorker::writeNewest(std::string name, Work work, Failed failed) {
  Task task = taskOf(name, std::move(work), std::move(failed));
  const auto running = std::ranges::find_if(jobs_, [&name](const Job& job) { return job.onlyNewest && job.name == name; });
  if (running != jobs_.end()) {
    running->next = std::move(task);
    return;
  }
  Job& job = jobs_.emplace_back();
  job.name = std::move(name);
  job.writes = true;
  job.onlyNewest = true;
  start(job, std::move(task));
}

void FileWorker::giveUpWrites() {
  for (Job& job : jobs_) job.givenUp = job.writes;
}

std::vector<std::string> FileWorker::writes() const {
  std::vector<std::string> names;
  for (const Job& job : jobs_) {
    if (job.writes && !job.givenUp) names.push_back(job.name);
  }
  return names;
}

bool FileWorker::reads() const {
  return std::ranges::any_of(jobs_, [](const Job& job) { return !job.writes; });
}

void FileWorker::start(Job& job, Task task) {
  const auto at = std::ranges::find_if(jobs_, [&job](const Job& one) { return &one == &job; });
  job.ended = std::make_shared<std::atomic<bool>>(false);
  auto unfinished = job.writes ? std::make_shared<gui_events::UnfinishedWrite>() : nullptr;
  job.thread = std::thread([shared = shared_, ended = job.ended, this, at, task = std::move(task),
                            unfinished = std::move(unfinished)]() mutable {
    Then then = task.answer();
    unfinished.reset();
    ended->store(true);
    const std::lock_guard lock(shared->mutex);
    if (shared->queue == nullptr) return;
    shared->queue->post([shared, this, at, then = std::move(then)](const gui_events::GuiEventHandlers&) {
      if (shared->queue != nullptr) finished(at, then);
    });
  });
}

void FileWorker::finished(std::list<Job>::iterator job, const Then& then) {
  job->thread.detach();
  if (job->next) {
    Task next = std::move(*job->next);
    job->next.reset();
    job->givenUp = false;
    start(*job, std::move(next));
  } else {
    jobs_.erase(job);
  }
  if (then) then();
}

}
