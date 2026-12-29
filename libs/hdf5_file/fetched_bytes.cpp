/*
 * SPDX-License-Identifier: MIT
 */

#include "fetched_bytes.h"

#include <algorithm>
#include <utility>

namespace bitoscope::hdf5 {

const FetchedBytes::Block* FetchedBytes::storedBlock(uint64_t start) const {
  static constexpr Block kBehindEnd{};
  if (start >= storedSize_) return &kBehindEnd;
  const auto block = stored_.find(start);
  return block == stored_.end() ? nullptr : &block->second;
}

bool FetchedBytes::read(uint64_t at, std::span<uint8_t> out) {
  const uint64_t end = at + out.size();
  bool all = true;
  for (uint64_t start = at - at % kBlockBytes; start < end; start += kBlockBytes) {
    const auto changed = changed_.find(start);
    const Block* block = changed != changed_.end() ? &changed->second : storedBlock(start);
    if (block == nullptr) {
      all = false;
      continue;
    }
    const uint64_t from = (std::max)(at, start);
    const uint64_t to = (std::min)(end, start + kBlockBytes);
    std::ranges::copy(std::span(*block).subspan(static_cast<size_t>(from - start), static_cast<size_t>(to - from)),
                      out.begin() + static_cast<std::ptrdiff_t>(from - at));
  }
  if (!all) lacking_.push_back({at, out.size()});
  return all;
}

bool FetchedBytes::readSamples(uint64_t at, std::span<uint8_t> out) {
  for (const Piece& piece : samples_) {
    if (at < piece.at || at + out.size() > piece.at + piece.bytes.size()) continue;
    std::ranges::copy(std::span(piece.bytes).subspan(static_cast<size_t>(at - piece.at), out.size()), out.begin());
    return true;
  }
  constexpr bool samples = true;
  lacking_.push_back({at, out.size(), samples});
  return false;
}

void FetchedBytes::write(uint64_t at, std::span<const uint8_t> bytes) {
  changes_.push_back({at, {bytes.begin(), bytes.end()}});
  const uint64_t end = at + bytes.size();
  size_ = (std::max)(size_, end);
  for (uint64_t start = at - at % kBlockBytes; start < end; start += kBlockBytes) {
    const auto [block, isNew] = changed_.try_emplace(start);
    if (isNew) {
      if (const Block* before = storedBlock(start)) {
        block->second = *before;
      } else {
        lacking_.push_back({start, kBlockBytes});
      }
    }
    const uint64_t from = (std::max)(at, start);
    const uint64_t to = (std::min)(end, start + kBlockBytes);
    std::ranges::copy(bytes.subspan(static_cast<size_t>(from - at), static_cast<size_t>(to - from)),
                      block->second.begin() + static_cast<std::ptrdiff_t>(from - start));
  }
}

std::expected<void, std::string> FetchedBytes::fetchLacking(const Fetch& fetch) {
  for (const Range& range : std::exchange(lacking_, {})) {
    if (range.samples) {
      Piece piece{range.at, std::vector<uint8_t>(static_cast<size_t>(range.bytes))};
      if (auto fetched = fetch(piece.at, piece.bytes); !fetched) return fetched;
      samples_.push_back(std::move(piece));
      continue;
    }
    uint64_t start = range.at - range.at % kBlockBytes;
    while (stored_.contains(start)) start += kBlockBytes;
    if (start >= range.at + range.bytes) continue;
    const bool goesOn = start >= fetchedTo_ && start - fetchedTo_ <= kBlockBytes;
    bytesAhead_ = goesOn ? (std::min)(2 * bytesAhead_, kMostBytesAhead) : kBlockBytes;
    const uint64_t end = (std::min)((std::max)(range.at + range.bytes, start + bytesAhead_), storedSize_);
    for (; start < end; start += kBlockBytes) {
      if (stored_.contains(start)) continue;
      Block block;
      if (auto fetched = fetch(start, block); !fetched) return fetched;
      stored_.emplace(start, block);
    }
    fetchedTo_ = start;
  }
  return {};
}

void FetchedBytes::forgetChanges() {
  changed_.clear();
  changes_.clear();
  size_ = storedSize_;
}

}
