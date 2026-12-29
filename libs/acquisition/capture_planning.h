/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "acquisition.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "ring_config.h"
#include "source_maker.h"

namespace bitoscope::acquisition {

struct HeldBack {
  uint64_t outside_arena = 0;
  uint64_t trigger_events = 0;
  uint64_t decoder_lines = 0;
  std::function<uint64_t(uint64_t)> for_arena;
};

struct CapturePlanning {
  uint32_t pack_workers = 0;
  trigger_items::SourceNeeds decoders;
  bitoscope::capture::CapturePlan plan;
  RingGeometry ring_geometry;
  HeldBack held_back;
  bitoscope::capture::AllocatorSettings settings;
  bitoscope::capture::ArenaShape shape;
  bool taken_as_it_grows = false;
};

std::vector<uint32_t> capturedChannels(uint32_t channel_mask);

std::expected<trigger_items::SourceRequest, std::string> decodersOf(const AcquireRequest& request,
                                                                                uint32_t samples_per_window);

std::expected<trigger_items::SourceNeeds, std::string> leastNeedsOfDecoders(const AcquireRequest& request,
                                                                            const AcquisitionSeams& seams);

std::string noDecodersForTrigger();

void addNeeds(trigger_items::SourceNeeds& all, const trigger_items::SourceNeeds& one);

std::expected<bitoscope::capture::CapturePlan, std::string> planCapture(const AcquireRequest& request,
                                                                        const AcquisitionSeams& seams,
                                                                        const trigger_items::SourceNeeds& decoders = {});

std::expected<RingGeometry, std::string> ringGeometryFor(const AcquireRequest& request,
                                                         const AcquisitionSeams& seams);

std::expected<RingGeometry, std::string> ringBesideArena(const RingGeometry& largest,
                                                         const bitoscope::capture::CapturePlan& plan,
                                                         const AcquireRequest& request,
                                                         const std::optional<uint64_t>& reserve_bytes,
                                                         const AcquisitionSeams& seams,
                                                         const trigger_items::SourceNeeds& decoders = {});

std::expected<HeldBack, std::string> heldBackFor(const bitoscope::capture::CapturePlan& plan,
                                                 const AcquireRequest& request,
                                                 const std::optional<RingGeometry>& geometry,
                                                 const trigger_items::SourceNeeds& decoders = {});

bitoscope::capture::AllocatorSettings arenaSettings(const AcquireRequest& request, const SessionRequest& session,
                                                    const AcquisitionSeams& seams);

std::string couldNotReserve(const std::string& why);

std::expected<CapturePlanning, std::string> planSingleDevice(const AcquireRequest& request,
                                                             const SessionRequest& session,
                                                             const AcquisitionSeams& seams,
                                                             const trigger_items::SourceNeeds& decoders);

std::expected<bitoscope::capture::Reservation, std::string> countedReservation(const CapturePlanning& planning);

}
