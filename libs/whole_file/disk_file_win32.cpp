/*
 * SPDX-License-Identifier: MIT
 */

#include "disk_file.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

namespace bitoscope::whole_file {

namespace {

constexpr size_t kMostAtOnce = size_t{1} << 30;

std::error_code systemError(DWORD error) { return {static_cast<int>(error), std::system_category()}; }

std::error_code lastError() { return systemError(GetLastError()); }

HANDLE handleOf(intptr_t handle) { return reinterpret_cast<HANDLE>(handle); }

OVERLAPPED placeOf(uint64_t at) {
  OVERLAPPED place{};
  place.Offset = static_cast<DWORD>(at);
  place.OffsetHigh = static_cast<DWORD>(at >> 32);
  return place;
}

template <typename Attempt>
DWORD untilOtherIsDone(Attempt attempt) {
  constexpr std::chrono::milliseconds longestWait{1000};
  constexpr std::chrono::milliseconds pause{10};
  const auto end = std::chrono::steady_clock::now() + longestWait;
  while (true) {
    const auto [error, mayPass] = attempt();
    if (!mayPass || std::chrono::steady_clock::now() >= end) return error;
    std::this_thread::sleep_for(pause);
  }
}

struct Outcome {
  DWORD error = ERROR_SUCCESS;
  bool mayPass = false;
};

bool isFixedInPlace(const std::filesystem::path& target) {
  const DWORD attributes = GetFileAttributesW(target.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) != 0;
}

bool isHeldOpen(const std::filesystem::path& file) {
  constexpr DWORD sharedWithAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  const HANDLE handle =
      CreateFileW(file.c_str(), DELETE, sharedWithAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
  CloseHandle(handle);
  return false;
}

}

std::expected<DiskFile, std::error_code> DiskFile::open(const std::filesystem::path& path, Use use) {
  const DWORD access = use == Use::Read ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
  const DWORD creation = use == Use::CreateNew ? CREATE_NEW : OPEN_EXISTING;
  const DWORD shared = FILE_SHARE_READ | FILE_SHARE_WRITE | (use == Use::Read ? FILE_SHARE_DELETE : 0);
  HANDLE handle = INVALID_HANDLE_VALUE;
  const DWORD error = untilOtherIsDone([&] {
    handle = CreateFileW(path.c_str(), access, shared, nullptr, creation, FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD failure = handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    return Outcome{failure, failure == ERROR_SHARING_VIOLATION};
  });
  if (error != ERROR_SUCCESS) return std::unexpected(systemError(error));
  return DiskFile(reinterpret_cast<intptr_t>(handle));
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
  const DWORD flags = LOCKFILE_FAIL_IMMEDIATELY | (lock == Lock::Exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0);
  OVERLAPPED firstByteThatHdf5Locks{};
  constexpr DWORD asManyBytesAsHdf5Locks = MAXDWORD;
  return LockFileEx(handleOf(handle_), flags, 0, asManyBytesAsHdf5Locks, asManyBytesAsHdf5Locks,
                    &firstByteThatHdf5Locks) != 0 ||
         GetLastError() != ERROR_LOCK_VIOLATION;
}

std::expected<uint64_t, std::error_code> DiskFile::size() const {
  LARGE_INTEGER size{};
  if (GetFileSizeEx(handleOf(handle_), &size) == 0) return std::unexpected(lastError());
  return static_cast<uint64_t>(size.QuadPart);
}

std::expected<size_t, std::error_code> DiskFile::readAt(uint64_t at, std::span<uint8_t> out) const {
  size_t done = 0;
  while (done < out.size()) {
    OVERLAPPED place = placeOf(at + done);
    DWORD got = 0;
    const DWORD wanted = static_cast<DWORD>((std::min)(out.size() - done, kMostAtOnce));
    if (ReadFile(handleOf(handle_), out.data() + done, wanted, &got, &place) == 0) {
      if (GetLastError() == ERROR_HANDLE_EOF) break;
      return std::unexpected(lastError());
    }
    if (got == 0) break;
    done += got;
  }
  return done;
}

std::error_code DiskFile::writeAt(uint64_t at, std::span<const uint8_t> bytes) {
  size_t done = 0;
  while (done < bytes.size()) {
    OVERLAPPED place = placeOf(at + done);
    DWORD written = 0;
    const DWORD wanted = static_cast<DWORD>((std::min)(bytes.size() - done, kMostAtOnce));
    if (WriteFile(handleOf(handle_), bytes.data() + done, wanted, &written, &place) == 0) return lastError();
    done += written;
  }
  return {};
}

std::error_code DiskFile::resize(uint64_t size) {
  FILE_END_OF_FILE_INFO end{};
  end.EndOfFile.QuadPart = static_cast<LONGLONG>(size);
  const BOOL done = SetFileInformationByHandle(handleOf(handle_), FileEndOfFileInfo, &end, sizeof end);
  return done != 0 ? std::error_code() : lastError();
}

std::error_code DiskFile::sync() { return FlushFileBuffers(handleOf(handle_)) != 0 ? std::error_code() : lastError(); }

std::error_code DiskFile::close() {
  if (handle_ == kClosed) return {};
  return CloseHandle(handleOf(std::exchange(handle_, kClosed))) != 0 ? std::error_code() : lastError();
}

bool DiskFile::isStillNamed([[maybe_unused]] const std::filesystem::path& path) const { return true; }

bool isNotThere(const std::error_code& error) {
  const bool shareIsAway = error == systemError(ERROR_BAD_NETPATH) || error == systemError(ERROR_BAD_NET_NAME);
  return error == std::errc::no_such_file_or_directory && !shareIsAway;
}

bool isUsedByOther(const std::error_code& error) {
  return error == systemError(ERROR_SHARING_VIOLATION) || error == systemError(ERROR_LOCK_VIOLATION);
}

std::error_code moveIntoPlace(const std::filesystem::path& from, const std::filesystem::path& to, Existing existing) {
  const DWORD flags = MOVEFILE_WRITE_THROUGH | (existing == Existing::Replace ? MOVEFILE_REPLACE_EXISTING : 0);
  const DWORD error = untilOtherIsDone([&] {
    const DWORD failure = MoveFileExW(from.c_str(), to.c_str(), flags) != 0 ? ERROR_SUCCESS : GetLastError();
    const bool refused = failure == ERROR_ACCESS_DENIED || failure == ERROR_SHARING_VIOLATION;
    return Outcome{failure, refused && !isFixedInPlace(to)};
  });
  if (error == ERROR_ACCESS_DENIED && isHeldOpen(to)) return systemError(ERROR_SHARING_VIOLATION);
  return error == ERROR_SUCCESS ? std::error_code() : systemError(error);
}

}
