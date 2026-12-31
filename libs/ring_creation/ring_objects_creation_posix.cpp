/*
 * SPDX-License-Identifier: MIT
 */

#include "ring_objects_creation.h"

#include <format>
#include <optional>

#include <cerrno>
#include <fcntl.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/statvfs.h>
#endif

#include "numbers_as_text.h"
#include "ring_object_names.h"

namespace bitoscope::bulk_ring {

using display_text::withThousands;

namespace {

#if defined(__linux__)

std::string sizeText(uint64_t bytes) {
  constexpr uint64_t kMiB = 1024 * 1024;
  constexpr uint64_t kGiB = 1024 * kMiB;
  const uint64_t unit = bytes < kGiB ? kMiB : kGiB;
  return std::format("{}.{} {}", bytes / unit, bytes % unit * 10 / unit, unit == kGiB ? "GiB" : "MiB");
}

std::optional<uint64_t> freeSharedMemory(int fd) {
  struct statvfs space {};
  if (::fstatvfs(fd, &space) != 0) return std::nullopt;
  const bool has_no_size_limit = space.f_blocks == 0;
  if (has_no_size_limit) return std::nullopt;
  return uint64_t{space.f_bavail} * space.f_frsize;
}

std::expected<void, std::string> reserve(int fd, uint64_t bytes) {
  const auto lacksRoom = [&] {
    const auto free = freeSharedMemory(fd);
    return free && *free < bytes ? free : std::nullopt;
  };
  const auto refusal = [bytes](uint64_t free) {
    return std::unexpected(std::format("shared memory (/dev/shm) has {} free, and ring needs {}: free some of it, make it "
                                       "larger (container: option --shm-size) or choose smaller ring",
                                       sizeText(free), sizeText(bytes)));
  };
  if (const auto left_to_others = lacksRoom()) return refusal(*left_to_others);
  int error = 0;
  do {
    error = ::posix_fallocate(fd, 0, static_cast<off_t>(bytes));
  } while (error == EINTR);
  if (error == 0) return {};
  if (error == ENOSPC) {
    if (const auto free = lacksRoom()) return refusal(*free);
  }
  return std::unexpected(std::format("cannot reserve {} of shared memory: {}", sizeText(bytes), systemErrorText(error)));
}

#endif

}

std::expected<SharedMapping, std::string> createSharedMapping(std::string_view name, uint64_t bytes) {
  std::string kept(name);
  const ObjectPath object = systemObjectName(name);
  const int fd = ::shm_open(object.text, O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) {
    const int error = errno;
    if (error == EEXIST) {
      return std::unexpected(std::format("cannot create ring \"{}\": mapping of that name already exists", name));
    }
    return std::unexpected(std::format("cannot create ring \"{}\": shm_open: {}", name, systemErrorText(error)));
  }
  if (::ftruncate(fd, static_cast<off_t>(bytes)) != 0) {
    const int error = errno;
    ::close(fd);
    ::shm_unlink(object.text);
    return std::unexpected(std::format("cannot size ring \"{}\" to {} bytes: {}", name, withThousands(bytes),
                                       systemErrorText(error)));
  }
#if defined(__linux__)
  if (auto reserved = reserve(fd, bytes); !reserved) {
    ::close(fd);
    ::shm_unlink(object.text);
    return std::unexpected(std::format("cannot create ring \"{}\": {}", name, reserved.error()));
  }
#endif
  void* view = ::mmap(nullptr, static_cast<size_t>(bytes), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  const int error = errno;
  ::close(fd);
  if (view == MAP_FAILED) {
    ::shm_unlink(object.text);
    return std::unexpected(std::format("cannot map ring \"{}\": {}", name, systemErrorText(error)));
  }
  return SharedMapping(std::move(kept), NameIs::created, view, SharedMapping::Unmap{static_cast<size_t>(bytes), nullptr});
}

std::expected<WakeObject, std::string> createWakeObject(std::string_view ring_name, std::string_view name) {
  std::string kept(name);
  const ObjectPath path = systemObjectName(name);
  sem_t* sem = ::sem_open(path.text, O_CREAT | O_EXCL, 0600, 0u);
  if (sem == SEM_FAILED) {
    const int error = errno;
    if (error == EEXIST) {
      return std::unexpected(std::format("cannot create ring \"{}\": its wake-up semaphore \"{}\" already exists",
                                         ring_name, name));
    }
    return std::unexpected(std::format("cannot create wake-up semaphore \"{}\" of ring \"{}\": sem_open: {}", name,
                                       ring_name, systemErrorText(error)));
  }
  return WakeObject(std::move(kept), NameIs::created, sem);
}

}
