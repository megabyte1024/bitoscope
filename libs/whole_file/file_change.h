/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "disk_file.h"

namespace bitoscope::whole_file {

struct WriteStep {
  uint64_t at = 0;
  std::span<const uint8_t> bytes;
};
struct SyncStep {};
struct ResizeStep {
  uint64_t size = 0;
};
using StoreStep = std::variant<WriteStep, SyncStep, ResizeStep>;

struct StorePlan {
  std::vector<uint8_t> note;
  std::vector<StoreStep> untilSafe;
  std::vector<StoreStep> intoPlace;
};

class FileChange {
 public:
  enum class Use { Read, Change };

  static std::expected<FileChange, std::string> open(const std::filesystem::path& path, Use use);

  bool foundUnfinished() const { return foundUnfinished_; }
  uint64_t size() const { return size_; }
  std::expected<void, std::string> read(uint64_t at, std::span<uint8_t> out) const;
  std::expected<void, std::string> write(uint64_t at, std::span<const uint8_t> bytes);
  void resize(uint64_t size);

  StorePlan plan() const;
  std::expected<void, std::string> store();
  bool isStillNamed() const { return file_.isStillNamed(path_); }

 private:
  static constexpr size_t kPageBytes = 4096;
  using Page = std::array<uint8_t, kPageBytes>;

  FileChange(std::filesystem::path path, DiskFile file, uint64_t size);
  std::expected<void, std::string> takeUnfinished();

  std::filesystem::path path_;
  DiskFile file_;
  uint64_t storedSize_ = 0;
  uint64_t size_ = 0;
  std::map<uint64_t, Page> pages_;
  bool foundUnfinished_ = false;
};

}
