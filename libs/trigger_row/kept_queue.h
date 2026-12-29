/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace bitoscope::trigger_row {

template <typename Entry>
class KeptQueue {
  static_assert(std::is_trivially_copyable_v<Entry>);

 public:
  static constexpr size_t kChunkEntries = 1'000 / sizeof(Entry);

 private:
  struct Chunk {
    std::array<Entry, kChunkEntries> entries;
    std::unique_ptr<Chunk> next;
    Chunk* previous = nullptr;

    Entry* begin() { return entries.data(); }
    Entry* end() { return entries.data() + kChunkEntries; }
  };

 public:
  class Iterator {
   public:
    using value_type = Entry;
    using difference_type = std::ptrdiff_t;

    Iterator() = default;
    Iterator(Chunk* chunk, const Entry* at) : chunk_(chunk), at_(at) { goToChunkOfEntry(); }

    const Entry& operator*() const { return *at_; }
    const Entry* operator->() const { return at_; }
    Iterator& operator++() {
      ++at_;
      goToChunkOfEntry();
      return *this;
    }
    Iterator operator++(int) {
      Iterator before = *this;
      ++*this;
      return before;
    }
    bool operator==(const Iterator& other) const { return at_ == other.at_; }

   private:
    void goToChunkOfEntry() {
      if (chunk_ == nullptr || at_ != chunk_->end() || !chunk_->next) return;
      chunk_ = chunk_->next.get();
      at_ = chunk_->begin();
    }

    Chunk* chunk_ = nullptr;
    const Entry* at_ = nullptr;
  };

  KeptQueue() = default;
  KeptQueue(const KeptQueue& other) {
    for (const Entry& entry : other) push_back(entry);
  }
  KeptQueue(KeptQueue&& other) noexcept { swap(other); }
  KeptQueue& operator=(KeptQueue other) noexcept {
    swap(other);
    return *this;
  }
  ~KeptQueue() {
    while (firstChunk_) dropFirstChunk();
  }

  bool empty() const { return first_ == last_; }
  size_t size() const {
    if (chunks_ <= 1) return static_cast<size_t>(last_ - first_);
    const auto inFirst = static_cast<size_t>(endOfFirst_ - first_);
    return inFirst + (chunks_ - 2) * kChunkEntries + static_cast<size_t>(last_ - lastChunk_->begin());
  }
  size_t bytes() const { return chunks_ * sizeof(Chunk); }

  Iterator begin() const { return Iterator(firstChunk_.get(), first_); }
  Iterator end() const { return Iterator(lastChunk_, last_); }

  Entry& front() { return *first_; }
  const Entry& front() const { return *first_; }
  Entry& back() { return last_ != lastChunk_->begin() ? last_[-1] : lastChunk_->previous->end()[-1]; }

  void push_back(const Entry& entry) { pushIf(true, entry); }
  void pushIf(bool wanted, const Entry& entry) {
    if (last_ == endOfLast_) addChunk();
    *last_ = entry;
    last_ += wanted ? 1 : 0;
  }

  void pop_front() {
    ++first_;
    if (first_ != endOfFirst_ || chunks_ == 1) return;
    dropFirstChunk();
    first_ = firstChunk_->begin();
    endOfFirst_ = firstChunk_->end();
  }

  void clear() { clearIf(true); }
  void clearIf(bool wanted) {
    if (chunks_ > 1 && wanted) {
      while (chunks_ > 1) dropFirstChunk();
      endOfFirst_ = endOfLast_;
    }
    first_ = wanted ? last_ : first_;
  }

 private:
  void addChunk() {
    if (empty() && chunks_ == 1) {
      first_ = last_ = lastChunk_->begin();
      return;
    }
    auto made = std::make_unique_for_overwrite<Chunk>();
    made->previous = lastChunk_;
    Chunk* const added = made.get();
    (lastChunk_ != nullptr ? lastChunk_->next : firstChunk_) = std::move(made);
    lastChunk_ = added;
    ++chunks_;
    last_ = added->begin();
    endOfLast_ = added->end();
    if (chunks_ > 1) return;
    first_ = last_;
    endOfFirst_ = endOfLast_;
  }

  void dropFirstChunk() {
    firstChunk_ = std::move(firstChunk_->next);
    if (firstChunk_) firstChunk_->previous = nullptr;
    --chunks_;
  }

  void swap(KeptQueue& other) noexcept {
    std::swap(firstChunk_, other.firstChunk_);
    std::swap(lastChunk_, other.lastChunk_);
    std::swap(chunks_, other.chunks_);
    std::swap(first_, other.first_);
    std::swap(endOfFirst_, other.endOfFirst_);
    std::swap(last_, other.last_);
    std::swap(endOfLast_, other.endOfLast_);
  }

  std::unique_ptr<Chunk> firstChunk_;
  Chunk* lastChunk_ = nullptr;
  size_t chunks_ = 0;
  Entry* first_ = nullptr;
  Entry* endOfFirst_ = nullptr;
  Entry* last_ = nullptr;
  Entry* endOfLast_ = nullptr;
};

}
