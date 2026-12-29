/*
 * SPDX-License-Identifier: MIT
 */

#include "large_memory.h"

#include "wait_guard.h"

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#endif

namespace bitoscope::free_worker {

void mayFree(std::uint64_t bytes, std::string_view what) {
  if (bytes >= kLargeFreeBytes) wait_guard::mayWait(what);
}

#if defined(__linux__)
namespace {

constexpr std::size_t kMostWhileOtherThreadsWait = std::size_t{4} << 20;

}

void givePagesBack(const void* memory, std::size_t bytes) {
  if (bytes >= 2 * kMostWhileOtherThreadsWait) giveWholePagesBack(memory, bytes);
}

std::size_t giveWholePagesBack(const void* memory, std::size_t bytes) {
  const auto page = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
  const auto start = reinterpret_cast<std::uintptr_t>(memory);
  const std::uintptr_t first = (start + page - 1) / page * page;
  const std::uintptr_t end = (start + bytes) / page * page;
  for (std::uintptr_t at = first; at < end; at += kMostWhileOtherThreadsWait) {
    madvise(reinterpret_cast<void*>(at), (std::min)(kMostWhileOtherThreadsWait, static_cast<std::size_t>(end - at)),
            MADV_DONTNEED);
  }
  return end > first ? static_cast<std::size_t>(end - first) : 0;
}
#else
void givePagesBack(const void*, std::size_t) {}

std::size_t giveWholePagesBack(const void*, std::size_t) { return 0; }
#endif

}
