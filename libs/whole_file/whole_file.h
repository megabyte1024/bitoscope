/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "disk_file.h"

namespace bitoscope::whole_file {

std::string reasonText(const std::error_code& error);

struct NotWritten {
  NotWritten(std::string reason, bool isThere = false) : why(std::move(reason)), existsAlready(isThere) {}

  std::string why;
  bool existsAlready = false;
};

class WholeFile {
 public:
  static std::expected<WholeFile, std::string> beside(std::filesystem::path target);
  static std::expected<WholeFile, std::string> inMadeFolder(std::filesystem::path target);
  WholeFile(WholeFile&& other) noexcept;
  WholeFile& operator=(WholeFile&&) = delete;
  ~WholeFile();

  std::expected<void, std::string> write(std::string_view text);

  uint64_t size() const { return size_; }
  std::expected<void, std::string> readAt(uint64_t at, std::span<uint8_t> out) const;
  std::expected<void, std::string> writeAt(uint64_t at, std::span<const uint8_t> bytes);
  std::expected<void, std::string> resize(uint64_t size);

  std::expected<void, std::string> bringToDisk();
  std::expected<void, NotWritten> finish(Existing existing);

 private:
  WholeFile(std::filesystem::path target, std::filesystem::path temporary, DiskFile file);
  std::expected<void, std::string> flush();
  void discard();

  std::filesystem::path target_;
  std::filesystem::path temporary_;
  DiskFile file_;
  std::string waiting_;
  uint64_t size_ = 0;
};

std::expected<std::string, std::error_code> wholeTextOf(const std::filesystem::path& path);
std::expected<std::string, std::string> wholeTextOrReason(const std::filesystem::path& path);
std::expected<void, NotWritten> writeWholeFile(const std::filesystem::path& target, std::string_view text,
                                               Existing existing);

}
