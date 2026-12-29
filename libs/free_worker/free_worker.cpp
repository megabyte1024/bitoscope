/*
 * SPDX-License-Identifier: MIT
 */

#include "free_worker.h"

#include "wait_guard.h"

#include <new>
#include <utility>

namespace bitoscope::free_worker {

namespace {

thread_local FreeWorker* workerOfThread = nullptr;

}

FreeWorker::FreeWorker(Freed freed) : freed_(std::move(freed)) {
  thread_ = std::thread([this] { work(); });
}

FreeWorker::~FreeWorker() {
  if (newest()) wait_guard::mayWait("FreeWorker::~FreeWorker");
  {
    const std::lock_guard lock(mutex_);
    ending_ = true;
  }
  wake_.notify_one();
  thread_.join();
}

void FreeWorker::take(const Leaving& leaving) {
  {
    const std::lock_guard lock(mutex_);
    waiting_.push_back(leaving);
    ++taken_;
    bytesLeft_ += leaving.bytes;
  }
  wake_.notify_one();
}

std::optional<std::uint64_t> FreeWorker::newest() const {
  const std::lock_guard lock(mutex_);
  return done_ == taken_ ? std::nullopt : std::optional(taken_);
}

std::uint64_t FreeWorker::bytesLeft() const {
  const std::lock_guard lock(mutex_);
  return bytesLeft_;
}

void FreeWorker::work() {
  std::unique_lock lock(mutex_);
  for (;;) {
    wake_.wait(lock, [this] { return ending_ || !waiting_.empty(); });
    if (waiting_.empty()) return;
    const Leaving leaving = waiting_.front();
    waiting_.pop_front();
    lock.unlock();
    leaving.free(leaving.object);
    lock.lock();
    bytesLeft_ -= leaving.bytes;
    const std::uint64_t number = ++done_;
    lock.unlock();
    if (freed_) freed_(number);
    lock.lock();
  }
}

FreesElsewhere::FreesElsewhere(FreeWorker& worker) : before_(std::exchange(workerOfThread, &worker)) {}

FreesElsewhere::~FreesElsewhere() { workerOfThread = before_; }

void endOf(const Leaving& leaving) noexcept {
  if (workerOfThread != nullptr) {
    try {
      workerOfThread->take(leaving);
      return;
    } catch (const std::bad_alloc&) {
    }
  }
  leaving.free(leaving.object);
}

}
