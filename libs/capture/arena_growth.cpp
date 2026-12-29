/*
 * SPDX-License-Identifier: MIT
 */

#include "arena_growth.h"

#include <algorithm>
#include <format>
#include <new>
#include <span>
#include <utility>

namespace bitoscope::capture {

ArenaGrowth::ArenaGrowth(MemoryProbe& probe, BlockSource& source, const AllocatorSettings& settings,
                         const MemoryBudget& budget, uint64_t arena_bytes)
    : probe_(&probe),
      source_(&source),
      policy_(settings.policy),
      reread_every_blocks_((std::max)(settings.reread_every_blocks, uint32_t{1})),
      clearing_workers_(settings.clearing_workers),
      clearing_threads_(settings.clearing_threads),
      commit_without_clearing_(settings.commit_without_clearing),
      memory_(std::make_shared<ArenaMemory>(budget, arena_bytes)) {}

std::expected<std::shared_ptr<uint8_t[]>, BlockRefusal> ArenaGrowth::supply(uint64_t index, uint64_t bytes,
                                                                            const EndAskedFn& end_asked) {
  const auto refuse = [](std::string why) {
    return std::unexpected(BlockRefusal{BlockRefusal::Kind::Refused, std::move(why)});
  };
  if (policy_ == AllocationPolicy::Chunked && index != 0 && index % reread_every_blocks_ == 0) {
    if (auto refused = memory_->refusal(*probe_, index, bytes)) return refuse(std::move(*refused));
  }
  try {
    auto block = source_->allocate(bytes);
    if (!block) return refuse(std::format("allocation failed at block {}: {}", index, block.error()));
    const std::span<uint8_t> taken(block->get(), static_cast<size_t>(bytes));
    ClearingThreads& threads = clearing_threads_ != nullptr ? *clearing_threads_ : system_threads_;
    const std::span<const std::span<uint8_t>> blocks(&taken, 1);
    const bool whole = commit_without_clearing_ ? commitBlocks(blocks, clearing_workers_, threads, end_asked)
                                                : clearBlocks(blocks, clearing_workers_, threads, end_asked);
    if (!whole) {
      return std::unexpected(BlockRefusal{BlockRefusal::Kind::Stopped,
                                          std::format("capture ended while memory block {} was being taken", index)});
    }
    memory_->took(bytes);
    return std::move(*block);
  } catch (const std::bad_alloc&) {
    return refuse(std::format("allocation failed at block {}: std::bad_alloc", index));
  }
}

std::expected<Reservation, std::string> reservationWithoutBlocks(const CapturePlan& plan, const ArenaShape& shape) {
  Reservation reservation;
  reservation.plan = plan;
  reservation.slotsRequested = plan.slots();
  reservation.block_bytes = shape.block_bytes;
  reservation.arena_bytes = shape.arena_target;
  try {
    reservation.blocks.resize(static_cast<size_t>(shape.block_count));
  } catch (const std::bad_alloc&) {
    return std::unexpected("out of memory tracking capture's arena");
  }
  reservation.samplesFloor = guaranteedSamples(reservation);
  return reservation;
}

std::expected<GrowingArena, std::string> planGrowingArena(const CapturePlan& plan, MemoryProbe& probe,
                                                          BlockSource& source, const AllocatorSettings& settings) {
  auto budget = computeBudget(probe, settings.budget);
  if (!budget) return std::unexpected(budget.error());
  return planGrowingArena(plan, *budget, probe, source, settings);
}

std::expected<GrowingArena, std::string> planGrowingArena(const CapturePlan& plan, const MemoryBudget& budget,
                                                          MemoryProbe& probe, BlockSource& source,
                                                          const AllocatorSettings& settings) {
  auto shape = shapeArena(plan, budget, settings);
  if (!shape) return std::unexpected(shape.error());
  auto reservation = reservationWithoutBlocks(plan, *shape);
  if (!reservation) return std::unexpected(reservation.error());
  return GrowingArena{std::move(*reservation),
                      ArenaGrowth(probe, source, settings, shape->budget, shape->arena_target)};
}

}
