/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

#include "hdf5_lock.h"
#include "whole_file.h"

namespace bitoscope::hdf5 {

using FileId = int64_t;

class ReadFile {
 public:
  static std::expected<ReadFile, std::string> open(const std::filesystem::path& path);
  ReadFile(ReadFile&&) noexcept;
  ReadFile& operator=(ReadFile&&) = delete;
  ~ReadFile();

  template <typename Step>
  std::invoke_result_t<Step&, FileId> withHdf5(Step step) const {
    for (;;) {
      {
        const std::lock_guard lock(libraryMutex());
        const auto file = openedInHdf5();
        if (file) {
          auto result = step(*file);
          if (hadAllBytes()) return result;
        } else if (hadAllBytes()) {
          return std::unexpected(file.error());
        }
        closeInHdf5();
      }
      if (auto fetched = fetchLacking(); !fetched) return std::unexpected(std::move(fetched.error()));
    }
  }

  uint64_t size() const;
  std::expected<void, std::string> readAt(uint64_t at, std::span<uint8_t> out) const;

 private:
  struct Opened;
  explicit ReadFile(std::unique_ptr<Opened> opened);

  std::expected<FileId, std::string> openedInHdf5() const;
  void closeInHdf5() const;
  bool hadAllBytes() const;
  std::expected<void, std::string> fetchLacking() const;

  std::unique_ptr<Opened> opened_;
};

struct NotChanged {
  enum class By { Disk, Change, ReplacedMeanwhile };
  std::string why;
  By by = By::Disk;
};

std::expected<void, NotChanged> changeFile(const std::filesystem::path& path,
                                           const std::function<std::expected<void, std::string>(FileId file)>& change);

class NewFile {
 public:
  static std::expected<NewFile, std::string> beside(const std::filesystem::path& target);
  NewFile(NewFile&&) noexcept;
  NewFile& operator=(NewFile&&) = delete;
  ~NewFile();

  template <typename Step>
  std::invoke_result_t<Step&, FileId> withHdf5(Step step) const {
    auto result = [&] {
      const std::lock_guard lock(libraryMutex());
      return step(id_);
    }();
    if (auto stored = storeWritten(); !stored) return std::unexpected(std::move(stored.error()));
    return result;
  }

  std::expected<void, std::string> close();
  std::expected<void, whole_file::NotWritten> finish(whole_file::Existing existing);

 private:
  class Content;
  NewFile(std::filesystem::path target, std::shared_ptr<Content> content, FileId id);

  std::expected<void, std::string> storeWritten() const;

  std::filesystem::path target_;
  std::shared_ptr<Content> content_;
  FileId id_;
};

}
