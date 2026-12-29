/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "arena_block.h"
#include "arena_memory.h"
#include "block_clearing.h"
#include "capture_plan.h"
#include "history_ring_floor.h"
#include "memory_budget.h"
#include "memory_probe.h"

namespace bitoscope::capture {

inline constexpr uint64_t kArenaBlockBytes = 64ULL << 20;

class BlockSource {
 public:
  virtual ~BlockSource() = default;
  virtual std::expected<std::shared_ptr<uint8_t[]>, std::string> allocate(uint64_t bytes) = 0;
};

class SystemBlockSource final : public BlockSource {
 public:
  std::expected<std::shared_ptr<uint8_t[]>, std::string> allocate(uint64_t bytes) override {
    if (bytes > std::numeric_limits<size_t>::max()) {
      return std::unexpected(std::format("{} bytes does not fit this platform's address space",
                                         plan_detail::withThousands(bytes)));
    }
    try {
      return makeArenaBlock(static_cast<size_t>(bytes));
    } catch (const std::bad_alloc&) {
      return std::unexpected(std::format("out of memory allocating {} bytes", plan_detail::withThousands(bytes)));
    } catch (const std::length_error&) {
      return std::unexpected(std::format("cannot allocate {} bytes", plan_detail::withThousands(bytes)));
    }
  }
};

struct BlockRefusal {
  enum class Kind : uint8_t { Refused, Late, Stopped };
  Kind kind = Kind::Refused;
  std::string why;
};

class ArenaBlockSupply {
 public:
  virtual ~ArenaBlockSupply() = default;
  virtual std::expected<std::shared_ptr<uint8_t[]>, BlockRefusal> supply(uint64_t index, uint64_t bytes,
                                                                          const EndAskedFn& end_asked = {}) = 0;
  virtual void prepare([[maybe_unused]] uint64_t index, [[maybe_unused]] uint64_t bytes) {}
};

enum class AllocationPolicy { Whole, Chunked };

enum class ArenaCap : uint8_t { Plan, WholeSlotsWithRingMargin };

struct AllocatorSettings {
  AllocationPolicy policy = AllocationPolicy::Chunked;
  BudgetSettings budget;
  uint32_t reread_every_blocks = 8;
  uint64_t arena_block_bytes = 0;
  ArenaCap arena_cap = ArenaCap::Plan;
  uint32_t clearing_workers = 1;
  ClearingThreads* clearing_threads = nullptr;
  bool commit_without_clearing = false;
  EndAskedFn end_asked{};
};

class Reservation {
 public:
  Reservation() = default;
  Reservation(const Reservation&) = delete;
  Reservation& operator=(const Reservation&) = delete;
  Reservation(Reservation&&) = default;
  Reservation& operator=(Reservation&&) = default;

  uint64_t slotsRequested = 0;
  uint64_t samplesFloor = 0;
  std::vector<std::string> warnings;

  uint64_t arenaBytes() const { return arena_bytes; }
  uint64_t blockBytes() const { return block_bytes; }
  uint64_t blockCount() const { return blocks.size(); }

  uint64_t blockSize(uint64_t index) const {
    if (index >= blocks.size()) return 0;
    const uint64_t start = index * block_bytes;
    if (start >= arena_bytes) return 0;
    return (std::min)(block_bytes, arena_bytes - start);
  }

  std::span<uint8_t> block(uint64_t index) const {
    if (index >= blocks.size() || !blocks[index]) return {};
    return {blocks[index].get(), static_cast<size_t>(blockSize(index))};
  }

  std::span<uint8_t> at(uint64_t offset, uint64_t count) const {
    if (block_bytes == 0) return {};
    const uint64_t index = offset / block_bytes;
    const uint64_t within = offset % block_bytes;
    if (index >= blocks.size() || !blocks[index]) return {};
    const uint64_t size = blockSize(index);
    if (within > size || count > size - within) return {};
    return {blocks[index].get() + within, static_cast<size_t>(count)};
  }

  std::optional<uint64_t> place(uint64_t offset, uint64_t count) const {
    if (block_bytes == 0) return std::nullopt;
    uint64_t index = offset / block_bytes;
    uint64_t within = offset % block_bytes;
    while (index < blocks.size()) {
      const uint64_t size = blockSize(index);
      if (within <= size && count <= size - within) return index * block_bytes + within;
      ++index;
      within = 0;
    }
    return std::nullopt;
  }

  CapturePlan plan;
  uint64_t block_bytes = 0;
  uint64_t arena_bytes = 0;
  std::vector<std::shared_ptr<uint8_t[]>> blocks;
};

uint64_t guaranteedSamples(const Reservation& reservation);

inline std::string noWindowRefusal(const CapturePlan& plan, uint64_t budget_bytes, const ProgramWords& words) {
  return std::format(
      "memory budget of {} bytes holds less than one window of {} bytes ({} channels x {} samples); {}",
      plan_detail::withThousands(budget_bytes), plan_detail::withThousands(plan.slotBytes(0)), plan.channels(),
      plan_detail::withThousands(plan.slotSamples(0)),
      useOneOrFreeMemory({words.lower_rate, words.fewer_channels, words.larger_budget}));
}

struct ArenaShape {
  MemoryBudget budget;
  uint64_t arena_target = 0;
  uint64_t block_bytes = 0;
  uint64_t block_count = 0;
};

inline std::expected<ArenaShape, std::string> shapeArena(const CapturePlan& plan, const MemoryBudget& budget,
                                                         const AllocatorSettings& settings) {
  ArenaShape shape;
  shape.budget = budget;

  const uint64_t asked_block_bytes =
      settings.arena_block_bytes != 0 ? settings.arena_block_bytes : kArenaBlockBytes;
  const uint64_t cap_bytes = settings.arena_cap == ArenaCap::WholeSlotsWithRingMargin
                                 ? triggeredArenaCap(plan, asked_block_bytes)
                                 : plan.totalBytes();
  shape.arena_target = (std::min)(budget.bytes, cap_bytes);

  if (shape.arena_target < plan.slotBytes(0)) {
    return std::unexpected(noWindowRefusal(plan, budget.bytes, settings.budget.words));
  }
  shape.budget.held_back = budget_detail::heldBackFor(settings.budget, shape.arena_target);

  const uint64_t widest_segment_bytes = (uint64_t{plan.samplesPackedTogether()} + 7) / 8;
  shape.block_bytes = (std::max)((std::min)(asked_block_bytes, shape.arena_target), widest_segment_bytes);
  shape.block_count = (shape.arena_target + shape.block_bytes - 1) / shape.block_bytes;
  return shape;
}

inline std::expected<ArenaShape, std::string> shapeArena(const CapturePlan& plan, MemoryProbe& probe,
                                                         const AllocatorSettings& settings) {
  auto budget = computeBudget(probe, settings.budget);
  if (!budget) return std::unexpected(budget.error());
  return shapeArena(plan, *budget, settings);
}

inline std::expected<Reservation, std::string> takeArena(const CapturePlan& plan, const ArenaShape& shape,
                                                         ArenaMemory& memory, MemoryProbe& probe, BlockSource& source,
                                                         const AllocatorSettings& settings) {
  const uint64_t arena_target = shape.arena_target;
  const uint64_t block_bytes = shape.block_bytes;
  const uint64_t block_count = shape.block_count;

  Reservation reservation;
  reservation.plan = plan;
  reservation.slotsRequested = plan.slots();
  reservation.block_bytes = block_bytes;
  const uint64_t every = (std::max)(settings.reread_every_blocks, uint32_t{1});
  std::vector<std::span<uint8_t>> uncleared;
  try {
    reservation.blocks.reserve(static_cast<size_t>(block_count));
    uncleared.reserve(static_cast<size_t>((std::min)(every, block_count)));
  } catch (const std::bad_alloc&) {
    return std::unexpected("out of memory tracking capture's arena");
  }
  SystemClearingThreads system_threads;
  ClearingThreads& clearing_threads =
      settings.clearing_threads != nullptr ? *settings.clearing_threads : system_threads;
  const auto clearTaken = [&] {
    const bool cleared = clearBlocks(uncleared, settings.clearing_workers, clearing_threads, settings.end_asked);
    for (const std::span<uint8_t> block : uncleared) memory.took(block.size());
    uncleared.clear();
    return cleared && !(settings.end_asked && settings.end_asked());
  };
  const auto ended = [] { return std::unexpected("capture was ended while its memory was being taken"); };

  std::string stopped;
  for (uint64_t i = 0; i < block_count; ++i) {
    const uint64_t bytes = (std::min)(block_bytes, arena_target - i * block_bytes);

    if (i % every == 0 && !clearTaken()) return ended();
    if (settings.policy == AllocationPolicy::Chunked && i != 0 && i % every == 0) {
      if (auto refused = memory.refusal(probe, i, bytes)) {
        stopped = std::move(*refused);
        break;
      }
    }

    try {
      auto block = source.allocate(bytes);
      if (!block) {
        stopped = std::format("allocation failed at block {}: {}", i, block.error());
        break;
      }
      uncleared.emplace_back(block->get(), static_cast<size_t>(bytes));
      reservation.blocks.push_back(std::move(*block));
      reservation.arena_bytes += bytes;
    } catch (const std::bad_alloc&) {
      stopped = std::format("allocation failed at block {}: std::bad_alloc", i);
      break;
    }
  }
  if (!clearTaken()) return ended();

  reservation.samplesFloor = (std::min)(guaranteedSamples(reservation), plan.totalSamples());
  if (reservation.samplesFloor == 0) {
    if (!stopped.empty()) return std::unexpected(stopped);
    return std::unexpected(noWindowRefusal(plan, shape.budget.bytes, settings.budget.words));
  }

  if (!stopped.empty()) reservation.warnings.push_back(stopped);
  return reservation;
}

inline std::expected<Reservation, std::string> allocateCapture(
    const CapturePlan& plan, MemoryProbe& probe, BlockSource& source,
    const AllocatorSettings& settings, const ArenaPlannedFn& planned = {}) {
  auto shape = shapeArena(plan, probe, settings);
  if (!shape) return std::unexpected(shape.error());
  const auto memory = std::make_shared<ArenaMemory>(shape->budget, shape->arena_target);
  if (planned) planned(memory);
  return takeArena(plan, *shape, *memory, probe, source, settings);
}

}
