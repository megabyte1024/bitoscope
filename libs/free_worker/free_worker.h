/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <concepts>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace bitoscope::free_worker {

struct Leaving {
  const void* object = nullptr;
  void (*free)(const void* object) = nullptr;
  std::uint64_t bytes = 0;
};

class FreeWorker {
 public:
  using Freed = std::function<void(std::uint64_t number)>;

  explicit FreeWorker(Freed freed = {});
  ~FreeWorker();
  FreeWorker(const FreeWorker&) = delete;
  FreeWorker& operator=(const FreeWorker&) = delete;

  void take(const Leaving& leaving);

  std::optional<std::uint64_t> newest() const;
  std::uint64_t bytesLeft() const;

 private:
  void work();

  const Freed freed_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Leaving> waiting_;
  std::uint64_t taken_ = 0;
  std::uint64_t done_ = 0;
  std::uint64_t bytesLeft_ = 0;
  bool ending_ = false;
  std::thread thread_;
};

class FreesElsewhere {
 public:
  explicit FreesElsewhere(FreeWorker& worker);
  ~FreesElsewhere();
  FreesElsewhere(const FreesElsewhere&) = delete;
  FreesElsewhere& operator=(const FreesElsewhere&) = delete;

 private:
  FreeWorker* before_;
};

void endOf(const Leaving& leaving) noexcept;

template <class T>
  requires requires(const T& object) {
    { object.memoryBytes() } -> std::convertible_to<std::uint64_t>;
  }
std::shared_ptr<T> sharedFreedElsewhere(std::unique_ptr<T> object) {
  return std::shared_ptr<T>(object.release(), [](T* last) {
    if (last == nullptr) return;
    endOf({last, [](const void* freed) { delete static_cast<const T*>(freed); }, last->memoryBytes()});
  });
}

}
