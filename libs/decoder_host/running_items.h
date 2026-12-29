/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ipc_decoder.h"

namespace bitoscope::decoder_host {

inline constexpr size_t kItemsFullFrom = size_t{64} * 1024;
inline constexpr size_t kMostItemsWaiting = size_t{4} * 1024 * 1024;

class RunningItems {
 public:
  struct Taken {
    std::vector<ipc::decoder::StreamItem> items;
    uint64_t told = 0;
    bool last = false;
  };

  explicit RunningItems(size_t full_from = kItemsFullFrom, size_t most = kMostItemsWaiting);
  RunningItems(const RunningItems&) = delete;
  RunningItems& operator=(const RunningItems&) = delete;

  void add(std::span<const ipc::decoder::StreamItem> items);
  void tell(uint64_t mark);
  void end();

  bool full() const { return waiting() >= full_from_; }
  bool fullLately(std::chrono::milliseconds within) const;
  size_t waiting() const { return waiting_.load(std::memory_order_acquire); }

  bool open(std::function<void()> on_news);
  void close();
  std::expected<std::optional<Taken>, std::string> take(size_t most);

 private:
  struct Mark {
    uint64_t behind = 0;
    uint64_t told = 0;
  };

  void wakeReader();

  const size_t full_from_;
  const size_t most_;
  std::atomic<size_t> waiting_{0};
  std::atomic<std::chrono::steady_clock::time_point> last_full_{std::chrono::steady_clock::time_point::min()};

  std::mutex mutex_;
  std::deque<ipc::decoder::StreamItem> items_;
  std::deque<Mark> marks_;
  uint64_t added_ = 0;
  uint64_t taken_ = 0;
  uint64_t told_ = 0;
  bool overflowed_ = false;
  bool ended_ = false;
  bool last_taken_ = false;
  bool opened_ = false;
  bool closed_ = false;
  bool reader_waits_ = false;
  std::function<void()> on_news_;
};

class RunningOutputs {
 public:
  using Items = std::function<void(std::string_view output, std::span<const ipc::decoder::StreamItem> batch)>;

  void add(std::string output, std::shared_ptr<RunningItems> reader);

  std::vector<std::string> names() const;
  Items items() const;
  std::function<void(uint64_t told)> told() const;
  std::function<bool()> full() const;
  void end() const;

 private:
  using Readers = std::vector<std::pair<std::string, std::shared_ptr<RunningItems>>>;
  Readers readers_;
};

}
