/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <system_error>

namespace bitoscope::whole_file {

class DiskFile {
 public:
  enum class Use { Read, Change, CreateNew };
  enum class Lock { Shared, Exclusive };

  static std::expected<DiskFile, std::error_code> open(const std::filesystem::path& path, Use use);
  DiskFile(DiskFile&& other) noexcept;
  DiskFile& operator=(DiskFile&& other) noexcept;
  ~DiskFile();

  bool lock(Lock lock);
  std::expected<uint64_t, std::error_code> size() const;
  std::expected<size_t, std::error_code> readAt(uint64_t at, std::span<uint8_t> out) const;
  std::error_code writeAt(uint64_t at, std::span<const uint8_t> bytes);
  std::error_code resize(uint64_t size);
  std::error_code sync();
  std::error_code close();
  bool isStillNamed(const std::filesystem::path& path) const;

 private:
  explicit DiskFile(intptr_t handle) : handle_(handle) {}

  static constexpr intptr_t kClosed = -1;
  intptr_t handle_ = kClosed;
};

enum class Existing { Keep, Replace };

bool isNotThere(const std::error_code& error);
bool isUsedByOther(const std::error_code& error);
std::error_code moveIntoPlace(const std::filesystem::path& from, const std::filesystem::path& to, Existing existing);

}
