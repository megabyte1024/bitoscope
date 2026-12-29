/*
 * SPDX-License-Identifier: MIT
 */

#include "arena_memory.h"

#include <algorithm>
#include <format>

#include "capture_plan.h"

namespace bitoscope::capture {

ArenaMemory::ArenaMemory(const MemoryBudget& budget, uint64_t arena_bytes) : budget_(budget), arena_bytes_(arena_bytes) {}

uint64_t ArenaMemory::mayTake(uint64_t free_now) const {
  return mayTakeBeside(free_now, budget_.least_reserve, besideStillToCome());
}

std::optional<std::string> ArenaMemory::refusal(MemoryProbe& probe, uint64_t index, uint64_t bytes) const {
  using plan_detail::withThousands;
  const auto free_now = probe.freePhysicalBytes();
  if (!free_now) return std::format("could not re-read free RAM before block {}: {}", index, free_now.error());
  if (mayTake(*free_now) >= bytes) return std::nullopt;
  const std::string fell = std::format("free RAM fell to {} bytes before block {}; reserve of {} bytes",
                                       withThousands(*free_now), index, withThousands(budget_.least_reserve));
  const uint64_t beside = besideStillToCome();
  if (beside == 0) return std::format("{} is kept", fell);
  return std::format("{} plus {} bytes held back for what capture takes outside its arena are kept", fell,
                     withThousands(beside));
}

uint64_t ArenaMemory::stillNeededBytes() const {
  const uint64_t taken = takenBytes();
  if (taken >= arena_bytes_) return besideStillToCome();
  return budget_.reserve + besideStillToCome() + (arena_bytes_ - taken);
}

void ArenaMemory::took(uint64_t bytes) { taken_.fetch_add(bytes, std::memory_order_relaxed); }

uint64_t ArenaMemory::takenBytes() const { return taken_.load(std::memory_order_relaxed); }

void ArenaMemory::holdsRing(uint64_t bytes) { ring_.store(bytes, std::memory_order_relaxed); }

void ArenaMemory::holdsBuffers(uint64_t bytes) { buffers_.store(bytes, std::memory_order_relaxed); }

uint64_t ArenaMemory::besideBytes() const {
  return ring_.load(std::memory_order_relaxed) + buffers_.load(std::memory_order_relaxed) + pageTableBytes(takenBytes());
}

uint64_t ArenaMemory::besideStillToCome() const {
  return budget_.held_back - (std::min)(budget_.held_back, besideBytes());
}

}
