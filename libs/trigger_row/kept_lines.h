/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <span>
#include <vector>

namespace bitoscope::trigger_row {

class KeptLines {
 public:
  static constexpr uint64_t kBlockSamples = 65'536;
  static size_t mostBytes(size_t lines, uint64_t samples);

  explicit KeptLines(size_t lines);

  struct Piece {
    std::span<const std::span<const uint8_t>> lines;
    uint64_t samples = 0;
  };

  void add(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample, uint64_t samples);
  Piece front();
  void drop(uint64_t samples);
  void letGo();

  bool empty() const { return samples_ == 0; }
  size_t bytes() const { return (used_.size() + free_.size()) * blockBytes(lines_); }

 private:
  using Block = std::unique_ptr<uint8_t[]>;

  static constexpr size_t kLineBytes = kBlockSamples / 8;
  static size_t blockBytes(size_t lines) { return lines * kLineBytes; }

  size_t lines_;
  std::deque<Block> used_;
  std::vector<Block> free_;
  uint64_t dropped_ = 0;
  uint64_t samples_ = 0;
  std::vector<std::span<const uint8_t>> front_;
};

}
