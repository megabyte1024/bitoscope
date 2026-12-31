/*
 * SPDX-License-Identifier: MIT
 */

#include "device_memory.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>

#include "memory_answer.h"
#include "mul_div.h"
#include "numbers_as_text.h"

namespace bitoscope::acquisition {

using display_text::withThousands;
using fixed_math::mulDivFloor;

namespace {

uint64_t sumUpToMost(uint64_t a, uint64_t b) {
  constexpr uint64_t kMost = capture::plan_detail::kMaxU64;
  return a > kMost - b ? kMost : a + b;
}

}

void DeviceMemory::plannedFor(const capture::CapturePlan& plan, const trigger_items::SourceNeeds& decoders) {
  plan_ = plan;
  decoders_ = decoders;
}

DeviceMemory::Done DeviceMemory::sizeRing() {
  auto geometry = ringGeometryFor(request_, seams_);
  if (!geometry) return std::unexpected(geometry.error());
  ring_ = *geometry;
  return {};
}

DeviceMemory::Done DeviceMemory::sizeHeldBack() {
  const auto geometry = ringBesideArena(ring_, *plan_, request_, session_.reserve_bytes, seams_, decoders_);
  if (!geometry) return std::unexpected(geometry.error());
  ring_ = *geometry;
  auto held_back = heldBackFor(*plan_, request_, ring_, decoders_);
  if (!held_back) return std::unexpected(held_back.error());
  held_back_ = std::move(*held_back);
  return {};
}

DeviceMemory::Done DeviceMemory::answer() {
  auto floor = answerFromFloor(*reservation_, request_.trigger, decoders_.historySamples, growth_.has_value(), seams_.words);
  if (!floor) return std::unexpected(std::move(floor.error()));
  for (const std::string& warning : reservation_->warnings) {
    warnings_.push_back(AcquireWarning{AcquireWarning::Kind::Memory, warning, std::nullopt});
  }
  if (*floor) warnings_.push_back(std::move(**floor));
  return {};
}

DeviceMemory::Done DeviceMemory::reserveAlone() {
  const auto planning = planWithPackersThatFit(request_, session_, seams_, decoders_);
  if (!planning) return std::unexpected(planning.error());
  const capture::ArenaShape& shape = planning->shape;
  ring_ = planning->ring_geometry;
  pack_workers_ = planning->pack_workers;
  const auto tellPlanned = [this](std::shared_ptr<capture::ArenaMemory> account) {
    account_ = std::move(account);
    if (seams_.on_memory_planned) seams_.on_memory_planned(account_);
  };
  if (!planning->taken_as_it_grows) {
    tellPlanned(std::make_shared<capture::ArenaMemory>(shape.budget, shape.arena_target));
    auto taken = capture::takeArena(planning->plan, shape, *account_, seams_.probe, seams_.blocks, planning->settings);
    if (!taken) return std::unexpected(couldNotReserve(taken.error()));
    reservation_.emplace(std::move(*taken));
    return answer();
  }
  auto counted = countedReservation(*planning);
  if (!counted) return std::unexpected(std::move(counted.error()));
  growth_.emplace(seams_.probe, seams_.blocks, planning->settings, shape.budget, shape.arena_target);
  tellPlanned(growth_->memory());
  auto first = growth_->supply(0, counted->blockSize(0), planning->settings.end_asked);
  if (!first) return std::unexpected(couldNotReserve(first.error().why));
  counted->blocks[0] = std::move(*first);
  reservation_.emplace(std::move(*counted));
  return answer();
}

std::expected<capture::Reservation, std::string> DeviceMemory::takeShare(uint64_t share,
                                                                         capture::ArenaMemory& account_of_session) const {
  const auto free = seams_.probe.freePhysicalBytes();
  if (!free) return std::unexpected(free.error());
  capture::MemoryBudget budget;
  budget.bytes = (std::min)(share, account_of_session.mayTake(*free));
  const capture::AllocatorSettings settings = arenaSettings(request_, session_, seams_);
  const auto shape = capture::shapeArena(*plan_, budget, settings);
  if (!shape) return std::unexpected(shape.error());
  auto reservation = capture::takeArena(*plan_, *shape, account_of_session, seams_.probe, seams_.blocks, settings);
  if (reservation && budget.bytes < share) {
    reservation->warnings.insert(reservation->warnings.begin(),
                                 std::format("free RAM fell after session's memory was planned: this device's share of "
                                             "{} bytes is cut to {} bytes",
                                             withThousands(share), withThousands(budget.bytes)));
  }
  return reservation;
}

DeviceMemory::Done DeviceMemory::reserveShare(uint64_t share, uint64_t of_bytes, capture::ArenaMemory& account_of_session) {
  auto reservation = takeShare(share, account_of_session);
  if (!reservation) {
    return std::unexpected(std::format("could not reserve memory for capture (share of {} bytes of "
                                       "session's {}) - nothing was started: {}",
                                       withThousands(share), withThousands(of_bytes), reservation.error()));
  }
  reservation_.emplace(std::move(*reservation));
  return answer();
}

std::chrono::milliseconds DeviceMemory::waitForBlock() const {
  if (seams_.for_test.block_wait) return *seams_.for_test.block_wait;
  constexpr uint64_t kBitsPerByte = 8;
  constexpr uint64_t kMilli = 1000;
  const uint64_t ring_bytes = uint64_t{ring_.slot_count} * ring_.slot_payload_bytes;
  const uint64_t channel_milli_hz = channelMilliHz();
  const uint64_t slack_ms = channel_milli_hz == 0 ? seams_.inactivity_timeout_ms
                                                  : mulDivFloor(ring_bytes, kBitsPerByte * kMilli * kMilli, channel_milli_hz);
  constexpr uint64_t kEnoughForSourceThatWaits = kPollMs;
  return std::chrono::milliseconds((std::min)((std::max)(slack_ms, kEnoughForSourceThatWaits), seams_.inactivity_timeout_ms));
}

std::shared_ptr<capture::BlockSupplyAhead> DeviceMemory::supplyWhileCapturing() {
  if (!growth_) return nullptr;
  return std::make_shared<capture::BlockSupplyAhead>(*growth_, waitForBlock(), seams_.for_test.clearing_threads);
}

std::expected<capture::MemoryBudget, std::string> budgetForAll(const std::vector<const DeviceMemory*>& devices,
                                                               const SessionRequest& session, const AcquisitionSeams& seams) {
  capture::BudgetSettings settings;
  settings.explicit_budget = session.memory_budget_bytes;
  settings.reserve = session.reserve_bytes;
  settings.words = seams.words;
  uint64_t held_back = 0;
  uint64_t total_rate = 0;
  for (const DeviceMemory* device : devices) {
    held_back = sumUpToMost(held_back, device->heldBack().outside_arena);
    total_rate += device->channelMilliHz();
    settings.trigger_events_in_held_back += device->heldBack().trigger_events;
    settings.decoder_lines_in_held_back += device->heldBack().decoder_lines;
  }
  settings.held_back = held_back;
  settings.held_back_for_arena = [&devices, total_rate](uint64_t budget_bytes) {
    uint64_t sum = 0;
    for (const DeviceMemory* device : devices) {
      const auto& for_arena = device->heldBack().for_arena;
      if (for_arena) sum = sumUpToMost(sum, for_arena(mulDivFloor(budget_bytes, device->channelMilliHz(), total_rate)));
    }
    return sum;
  };
  return capture::computeBudget(seams.probe, settings);
}

}
