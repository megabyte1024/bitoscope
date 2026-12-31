/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "acquisition.h"
#include "arena_growth.h"
#include "arena_memory.h"
#include "block_supply_ahead.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "capture_planning.h"
#include "ring_config.h"
#include "source_maker.h"

namespace bitoscope::acquisition {

class DeviceMemory {
 public:
  using Done = std::expected<void, std::string>;

  DeviceMemory(const AcquireRequest& request, const SessionRequest& session, const AcquisitionSeams& seams)
      : request_(request), session_(session), seams_(seams), pack_workers_(request.pack_workers) {}

  void plannedFor(const capture::CapturePlan& plan, const trigger_items::SourceNeeds& decoders);
  Done sizeRing();

  Done reserveAlone();

  Done sizeHeldBack();
  const HeldBack& heldBack() const { return held_back_; }
  uint64_t channelMilliHz() const { return uint64_t{plan_->channels()} * plan_->sampleRateMilliHz(); }
  Done reserveShare(uint64_t share, uint64_t of_bytes, capture::ArenaMemory& account_of_session);

  const RingGeometry& ring() const { return ring_; }
  uint32_t packWorkers() const { return pack_workers_; }
  const std::shared_ptr<capture::ArenaMemory>& account() const { return account_; }
  const std::vector<AcquireWarning>& warnings() const { return warnings_; }

  capture::Reservation take() { return std::move(*reservation_); }
  void giveBack(capture::Reservation reservation) { reservation_ = std::move(reservation); }
  std::shared_ptr<capture::BlockSupplyAhead> supplyWhileCapturing();

 private:
  Done answer();
  std::expected<capture::Reservation, std::string> takeShare(uint64_t share, capture::ArenaMemory& account_of_session) const;
  std::chrono::milliseconds waitForBlock() const;

  const AcquireRequest& request_;
  const SessionRequest& session_;
  const AcquisitionSeams& seams_;
  std::optional<capture::CapturePlan> plan_;
  trigger_items::SourceNeeds decoders_;
  RingGeometry ring_;
  uint32_t pack_workers_ = 0;
  HeldBack held_back_;
  std::optional<capture::Reservation> reservation_;
  std::shared_ptr<capture::ArenaMemory> account_;
  std::optional<capture::ArenaGrowth> growth_;
  std::vector<AcquireWarning> warnings_;
};

std::expected<capture::MemoryBudget, std::string> budgetForAll(const std::vector<const DeviceMemory*>& devices,
                                                               const SessionRequest& session, const AcquisitionSeams& seams);

}
