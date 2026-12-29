/*
 * SPDX-License-Identifier: MIT
 */

#include "disk_file.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <utility>

namespace bitoscope::whole_file {

namespace {

std::error_code lastError() { return {errno, std::generic_category()}; }

void keepNewNameAfterPowerFailure(const std::filesystem::path& file) {
  const std::filesystem::path folder = file.has_parent_path() ? file.parent_path() : std::filesystem::path(".");
  const int handle = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (handle < 0) return;
  ::fsync(handle);
  ::close(handle);
}

std::error_code moveToFreeName(const std::filesystem::path& from, const std::filesystem::path& to) {
#if defined(RENAME_NOREPLACE)
  if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return {};
  if (errno != EINVAL && errno != ENOSYS) return lastError();
#endif
  std::error_code ignored;
  if (std::filesystem::exists(std::filesystem::symlink_status(to, ignored))) {
    return std::make_error_code(std::errc::file_exists);
  }
  return ::rename(from.c_str(), to.c_str()) == 0 ? std::error_code() : lastError();
}

}

std::expected<DiskFile, std::error_code> DiskFile::open(const std::filesystem::path& path, Use use) {
  constexpr mode_t kReadAndWriteForAll = 0666;
  const int flags = use == Use::Read ? O_RDONLY : use == Use::Change ? O_RDWR : O_RDWR | O_CREAT | O_EXCL;
  const int handle = ::open(path.c_str(), flags | O_CLOEXEC, kReadAndWriteForAll);
  if (handle < 0) return std::unexpected(lastError());
  return DiskFile(handle);
}

DiskFile::DiskFile(DiskFile&& other) noexcept : handle_(std::exchange(other.handle_, kClosed)) {}

DiskFile& DiskFile::operator=(DiskFile&& other) noexcept {
  if (this != &other) {
    close();
    handle_ = std::exchange(other.handle_, kClosed);
  }
  return *this;
}

DiskFile::~DiskFile() { close(); }

bool DiskFile::lock(Lock lock) {
  const int kind = lock == Lock::Exclusive ? LOCK_EX : LOCK_SH;
  return ::flock(static_cast<int>(handle_), kind | LOCK_NB) == 0 || errno != EWOULDBLOCK;
}

std::expected<uint64_t, std::error_code> DiskFile::size() const {
  struct stat status{};
  if (::fstat(static_cast<int>(handle_), &status) != 0) return std::unexpected(lastError());
  return static_cast<uint64_t>(status.st_size);
}

std::expected<size_t, std::error_code> DiskFile::readAt(uint64_t at, std::span<uint8_t> out) const {
  size_t done = 0;
  while (done < out.size()) {
    const ssize_t n = ::pread(static_cast<int>(handle_), out.data() + done, out.size() - done, static_cast<off_t>(at + done));
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return std::unexpected(lastError());
    if (n == 0) break;
    done += static_cast<size_t>(n);
  }
  return done;
}

std::error_code DiskFile::writeAt(uint64_t at, std::span<const uint8_t> bytes) {
  size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t n =
        ::pwrite(static_cast<int>(handle_), bytes.data() + done, bytes.size() - done, static_cast<off_t>(at + done));
    if (n < 0 && errno == EINTR) continue;
    if (n < 0) return lastError();
    done += static_cast<size_t>(n);
  }
  return {};
}

std::error_code DiskFile::resize(uint64_t size) {
  return ::ftruncate(static_cast<int>(handle_), static_cast<off_t>(size)) == 0 ? std::error_code() : lastError();
}

std::error_code DiskFile::sync() {
  return ::fsync(static_cast<int>(handle_)) == 0 ? std::error_code() : lastError();
}

std::error_code DiskFile::close() {
  if (handle_ == kClosed) return {};
  return ::close(static_cast<int>(std::exchange(handle_, kClosed))) == 0 ? std::error_code() : lastError();
}

bool DiskFile::isStillNamed(const std::filesystem::path& path) const {
  struct stat own{};
  struct stat named{};
  return ::fstat(static_cast<int>(handle_), &own) == 0 && ::stat(path.c_str(), &named) == 0 &&
         own.st_dev == named.st_dev && own.st_ino == named.st_ino;
}

bool isNotThere(const std::error_code& error) {
  return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
}

bool isUsedByOther(const std::error_code& error) { return error == std::errc::text_file_busy; }

std::error_code moveIntoPlace(const std::filesystem::path& from, const std::filesystem::path& to, Existing existing) {
  if (existing == Existing::Keep) {
    if (const auto error = moveToFreeName(from, to)) return error;
  } else if (::rename(from.c_str(), to.c_str()) != 0) {
    return lastError();
  }
  keepNewNameAfterPowerFailure(to);
  return {};
}

}
