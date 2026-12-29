/*
 * SPDX-License-Identifier: MIT
 */

#include "running_items.h"

#include <algorithm>
#include <format>
#include <iterator>

#include "numbers_as_text.h"

namespace bitoscope::decoder_host {

RunningItems::RunningItems(size_t full_from, size_t most) : full_from_(full_from), most_(most) {}

bool RunningItems::fullLately(std::chrono::milliseconds within) const {
  return full() || last_full_.load(std::memory_order_relaxed) >= std::chrono::steady_clock::now() - within;
}

void RunningItems::wakeReader() {
  if (std::exchange(reader_waits_, false) && on_news_) on_news_();
}

void RunningItems::add(std::span<const ipc::decoder::StreamItem> items) {
  if (items.empty()) return;
  std::lock_guard lock(mutex_);
  if (closed_ || overflowed_) return;
  if (items.size() > most_ - items_.size()) {
    overflowed_ = true;
  } else {
    items_.insert(items_.end(), items.begin(), items.end());
    added_ += items.size();
    waiting_.store(items_.size(), std::memory_order_release);
  }
  wakeReader();
}

void RunningItems::tell(uint64_t mark) {
  std::lock_guard lock(mutex_);
  if (closed_ || overflowed_ || mark <= told_) return;
  told_ = mark;
  if (!marks_.empty() && marks_.back().behind == added_) {
    marks_.back().told = mark;
  } else {
    marks_.push_back({added_, mark});
  }
  wakeReader();
}

void RunningItems::end() {
  std::lock_guard lock(mutex_);
  if (std::exchange(ended_, true)) return;
  wakeReader();
}

bool RunningItems::open(std::function<void()> on_news) {
  std::lock_guard lock(mutex_);
  if (std::exchange(opened_, true)) return false;
  on_news_ = std::move(on_news);
  return true;
}

void RunningItems::close() {
  std::deque<ipc::decoder::StreamItem> dropped;
  std::lock_guard lock(mutex_);
  closed_ = true;
  on_news_ = nullptr;
  dropped.swap(items_);
  marks_.clear();
  waiting_.store(0, std::memory_order_release);
}

std::expected<std::optional<RunningItems::Taken>, std::string> RunningItems::take(size_t most) {
  std::lock_guard lock(mutex_);
  if (overflowed_) {
    return std::unexpected(std::format("more than {} items wait for it: it does not keep up",
                                       display_text::withThousands(most_)));
  }
  const bool over = ended_ && !last_taken_;
  if (closed_ || (items_.empty() && marks_.empty() && !over)) {
    reader_waits_ = true;
    return std::nullopt;
  }
  Taken taken;
  if (full()) last_full_.store(std::chrono::steady_clock::now(), std::memory_order_relaxed);
  const size_t n = (std::min)(most, items_.size());
  const auto until = items_.begin() + static_cast<std::ptrdiff_t>(n);
  taken.items.assign(items_.begin(), until);
  items_.erase(items_.begin(), until);
  taken_ += n;
  waiting_.store(items_.size(), std::memory_order_release);
  for (; !marks_.empty() && marks_.front().behind <= taken_; marks_.pop_front()) taken.told = marks_.front().told;
  taken.last = over && items_.empty();
  last_taken_ = last_taken_ || taken.last;
  return taken;
}

void RunningOutputs::add(std::string output, std::shared_ptr<RunningItems> reader) {
  readers_.emplace_back(std::move(output), std::move(reader));
}

std::vector<std::string> RunningOutputs::names() const {
  std::vector<std::string> names;
  for (const auto& [output, reader] : readers_) {
    if (std::ranges::find(names, output) == names.end()) names.push_back(output);
  }
  return names;
}

RunningOutputs::Items RunningOutputs::items() const {
  return [readers = readers_](std::string_view output, std::span<const ipc::decoder::StreamItem> batch) {
    for (const auto& [name, reader] : readers) {
      if (name == output) reader->add(batch);
    }
  };
}

std::function<void(uint64_t)> RunningOutputs::told() const {
  return [readers = readers_](uint64_t mark) {
    for (const auto& [name, reader] : readers) reader->tell(mark);
  };
}

std::function<bool()> RunningOutputs::full() const {
  return [readers = readers_] { return std::ranges::any_of(readers, [](const auto& r) { return r.second->full(); }); };
}

void RunningOutputs::end() const {
  for (const auto& [name, reader] : readers_) reader->end();
}

}
