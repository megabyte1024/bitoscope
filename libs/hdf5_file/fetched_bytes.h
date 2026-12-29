/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace bitoscope::hdf5 {

class FetchedBytes {
 public:
  using Fetch = std::function<std::expected<void, std::string>(uint64_t at, std::span<uint8_t> out)>;
  struct Piece {
    uint64_t at = 0;
    std::vector<uint8_t> bytes;
  };

  explicit FetchedBytes(uint64_t storedSize) : storedSize_(storedSize), size_(storedSize) {}

  uint64_t size() const { return size_; }
  bool read(uint64_t at, std::span<uint8_t> out);
  bool readSamples(uint64_t at, std::span<uint8_t> out);
  void write(uint64_t at, std::span<const uint8_t> bytes);
  void resize(uint64_t size) { size_ = size; }

  bool lacksAny() const { return !lacking_.empty(); }
  std::expected<void, std::string> fetchLacking(const Fetch& fetch);

  const std::vector<Piece>& changes() const { return changes_; }
  void forgetChanges();
  void forgetSamples() { samples_.clear(); }

 private:
  static constexpr size_t kBlockBytes = size_t{16} * 1024;
  static constexpr uint64_t kMostBytesAhead = uint64_t{1} << 20;
  using Block = std::array<uint8_t, kBlockBytes>;
  struct Range {
    uint64_t at = 0;
    uint64_t bytes = 0;
    bool samples = false;
  };

  const Block* storedBlock(uint64_t start) const;

  uint64_t storedSize_ = 0;
  uint64_t size_ = 0;
  std::map<uint64_t, Block> stored_;
  uint64_t fetchedTo_ = 0;
  uint64_t bytesAhead_ = kBlockBytes;
  std::map<uint64_t, Block> changed_;
  std::vector<Piece> samples_;
  std::vector<Piece> changes_;
  std::vector<Range> lacking_;
};

}
