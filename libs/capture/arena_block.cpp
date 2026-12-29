/*
 * SPDX-License-Identifier: MIT
 */

#include "arena_block.h"

#include "large_memory.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <new>
#endif

namespace bitoscope::capture {

#if defined(_WIN32)

namespace {

struct FreeVirtualAlloc {
  void operator()(uint8_t* block) const noexcept { VirtualFree(block, 0, MEM_RELEASE); }
};

size_t pageBytes() {
  SYSTEM_INFO system{};
  GetSystemInfo(&system);
  return system.dwPageSize;
}

}

std::shared_ptr<uint8_t[]> makeArenaBlock(size_t bytes) {
  void* const block = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (block == nullptr) throw std::bad_alloc();
  return std::shared_ptr<uint8_t[]>(static_cast<uint8_t*>(block), FreeVirtualAlloc{});
}

size_t givePagesOfBlockBack(const std::shared_ptr<uint8_t[]>& block, size_t from, size_t end) {
  const bool may_lie_in_heap = std::get_deleter<FreeVirtualAlloc>(block) == nullptr;
  if (may_lie_in_heap) return 0;
  const size_t page = pageBytes();
  const size_t first = (from + page - 1) / page * page;
  const size_t last = end / page * page;
  if (first >= last) return 0;
  return VirtualFree(block.get() + first, last - first, MEM_DECOMMIT) != 0 ? last - first : 0;
}

#else

std::shared_ptr<uint8_t[]> makeArenaBlock(size_t bytes) {
  return std::shared_ptr<uint8_t[]>(new uint8_t[bytes], [bytes](uint8_t* block) {
    free_worker::givePagesBack(block, bytes);
    delete[] block;
  });
}

size_t givePagesOfBlockBack(const std::shared_ptr<uint8_t[]>& block, size_t from, size_t end) {
  return from < end ? free_worker::giveWholePagesBack(block.get() + from, end - from) : 0;
}

#endif

}
