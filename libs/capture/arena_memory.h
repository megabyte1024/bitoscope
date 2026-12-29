/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "memory_budget.h"
#include "memory_probe.h"

namespace bitoscope::capture {

class ArenaMemory {
 public:
  ArenaMemory(const MemoryBudget& budget, uint64_t arena_bytes);

  uint64_t mayTake(uint64_t free_now) const;
  std::optional<std::string> refusal(MemoryProbe& probe, uint64_t index, uint64_t bytes) const;
  uint64_t stillNeededBytes() const;

  void took(uint64_t bytes);
  uint64_t takenBytes() const;
  void holdsRing(uint64_t bytes);
  void holdsBuffers(uint64_t bytes);
  uint64_t besideBytes() const;

 private:
  uint64_t besideStillToCome() const;

  MemoryBudget budget_;
  uint64_t arena_bytes_ = 0;
  std::atomic<uint64_t> taken_{0};
  std::atomic<uint64_t> ring_{0};
  std::atomic<uint64_t> buffers_{0};
};

using ArenaPlannedFn = std::function<void(std::shared_ptr<ArenaMemory> memory)>;

}
