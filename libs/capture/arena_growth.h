/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>

#include "arena_memory.h"
#include "block_clearing.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "memory_budget.h"
#include "memory_probe.h"

namespace bitoscope::capture {

class ArenaGrowth final : public ArenaBlockSupply {
 public:
  ArenaGrowth(MemoryProbe& probe, BlockSource& source, const AllocatorSettings& settings, const MemoryBudget& budget,
              uint64_t arena_bytes);

  std::expected<std::shared_ptr<uint8_t[]>, BlockRefusal> supply(uint64_t index, uint64_t bytes,
                                                                  const EndAskedFn& end_asked = {}) override;

  uint64_t bytesTaken() const { return memory_->takenBytes(); }
  std::shared_ptr<ArenaMemory> memory() const { return memory_; }

 private:
  MemoryProbe* probe_ = nullptr;
  BlockSource* source_ = nullptr;
  AllocationPolicy policy_ = AllocationPolicy::Chunked;
  uint32_t reread_every_blocks_ = 1;
  uint32_t clearing_workers_ = 1;
  ClearingThreads* clearing_threads_ = nullptr;
  bool commit_without_clearing_ = false;
  SystemClearingThreads system_threads_;
  std::shared_ptr<ArenaMemory> memory_;
};

std::expected<Reservation, std::string> reservationWithoutBlocks(const CapturePlan& plan, const ArenaShape& shape);

struct GrowingArena {
  Reservation reservation;
  ArenaGrowth growth;
};

std::expected<GrowingArena, std::string> planGrowingArena(const CapturePlan& plan, MemoryProbe& probe,
                                                          BlockSource& source, const AllocatorSettings& settings);

std::expected<GrowingArena, std::string> planGrowingArena(const CapturePlan& plan, const MemoryBudget& budget,
                                                          MemoryProbe& probe, BlockSource& source,
                                                          const AllocatorSettings& settings);

}
