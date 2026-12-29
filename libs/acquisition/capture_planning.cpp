/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_planning.h"

#include <algorithm>
#include <bit>
#include <format>
#include <utility>

#include "arena_growth.h"
#include "bound_row.h"
#include "history_ring_floor.h"
#include "row_engine.h"
#include "triggered_window.h"

namespace bitoscope::acquisition {

std::vector<uint32_t> capturedChannels(uint32_t channel_mask) {
  std::vector<uint32_t> channels;
  for (uint32_t c = 0; c < 32; ++c) {
    if ((channel_mask >> c) & 1u) channels.push_back(c);
  }
  return channels;
}

namespace {

using trigger_items::SourceNeeds;
using trigger_items::SourceRequest;

std::expected<trigger_row::BoundRow, std::string> boundTrigger(const AcquireRequest& request) {
  auto bound = trigger_row::bind(request.trigger->row, capturedChannels(request.channel_mask),
                                 request.sample_rate_milli_hz, request.trigger->vocabularies);
  if (!bound) return std::unexpected(std::format("cannot arm trigger: {}", trigger_row::problemText(bound.error())));
  return std::move(*bound);
}

}

std::expected<SourceRequest, std::string> decodersOf(const AcquireRequest& request, uint32_t samples_per_window) {
  SourceRequest asked;
  asked.sampleRateMilliHz = request.sample_rate_milli_hz;
  asked.capturedLines = static_cast<uint32_t>(std::popcount(request.channel_mask));
  asked.samplesPerWindow = samples_per_window;
  if (!request.trigger) return asked;
  const auto bound = boundTrigger(request);
  if (!bound) return std::unexpected(bound.error());
  for (const trigger_row::BoundDecoder& decoder : bound->decoders) {
    const trigger_row::RowDecoder& written = request.trigger->row.decoders[decoder.decoder];
    trigger_items::AskedDecoder one{written.name, written.decoder};
    for (size_t l = 0; l < written.lines.size(); ++l) one.places[written.lines[l].channel] = decoder.places[l];
    one.options = written.options;
    const auto source = std::ranges::find(bound->sources, decoder.decoder, &trigger_row::BoundSource::decoder);
    one.rows = trigger_row::rowsLookedAt(*bound, static_cast<uint32_t>(source - bound->sources.begin()));
    for (const trigger_row::BoundRead& read : decoder.reads) one.reads.push_back({read.input, read.from, read.output});
    asked.decoders.push_back(std::move(one));
  }
  return asked;
}

std::expected<SourceNeeds, std::string> leastNeedsOfDecoders(const AcquireRequest& request,
                                                             const AcquisitionSeams& seams) {
  const auto asked = decodersOf(request, seams.samples_per_window);
  if (!asked) return std::unexpected(asked.error());
  if (asked->decoders.empty()) return SourceNeeds{};
  if (seams.trigger_decoders == nullptr) return std::unexpected(noDecodersForTrigger());
  auto needs = seams.trigger_decoders->leastNeeds(*asked);
  if (!needs) return std::unexpected(std::format("cannot arm trigger: {}", needs.error()));
  return needs;
}

std::string noDecodersForTrigger() { return "cannot arm trigger: no decoder can run for it here"; }

void addNeeds(SourceNeeds& all, const SourceNeeds& one) {
  constexpr uint64_t kMost = bitoscope::capture::plan_detail::kMaxU64;
  all.historySamples = (std::max)(all.historySamples, one.historySamples);
  all.memoryBytes = one.memoryBytes > kMost - all.memoryBytes ? kMost : all.memoryBytes + one.memoryBytes;
}

std::expected<bitoscope::capture::CapturePlan, std::string> planCapture(const AcquireRequest& request,
                                                                        const AcquisitionSeams& seams,
                                                                        const SourceNeeds& decoders) {
  const uint32_t channels = static_cast<uint32_t>(std::popcount(request.channel_mask));
  uint64_t plan_total_samples = request.total_samples;
  if (request.trigger.has_value()) {
    if (const auto bound = boundTrigger(request); !bound) return std::unexpected(bound.error());
    if (const auto usable = bitoscope::capture::checkTriggeredWindow(seams.samples_per_window); !usable) {
      return std::unexpected(std::format("cannot arm trigger: {}", usable.error()));
    }
    const auto held = bitoscope::capture::triggeredPlanSamples(
        request.trigger->pre_trigger_samples, request.trigger->post_trigger_samples,
        bitoscope::capture::oldestHitSamples(decoders.historySamples, seams.samples_per_window),
        seams.samples_per_window);
    if (!held) return std::unexpected("cannot arm trigger: requested capture length is too long to plan");
    plan_total_samples = *held;
  }
  const bool history_is_evicted_by_window = request.trigger.has_value();
  const uint32_t packed_together = history_is_evicted_by_window
                                       ? seams.samples_per_window
                                       : bitoscope::capture::samplesPackedTogether(seams.samples_per_window);
  auto plan = bitoscope::capture::makeCapturePlan(channels, request.sample_rate_milli_hz, plan_total_samples,
                                                   seams.samples_per_window, packed_together);
  if (!plan) return std::unexpected(std::format("cannot plan capture: {}", plan.error()));
  return *plan;
}

std::expected<RingGeometry, std::string> ringGeometryFor(const AcquireRequest& request,
                                                         const AcquisitionSeams& seams) {
  if (seams.for_test.ring_geometry) return *seams.for_test.ring_geometry;
  auto geometry = ringGeometryForMiB(request.ring_mib);
  if (!geometry) {
    return std::unexpected(std::format("cannot size bulk ring - nothing was started: {}", geometry.error()));
  }
  return *geometry;
}

std::expected<RingGeometry, std::string> ringBesideArena(const RingGeometry& largest,
                                                         const bitoscope::capture::CapturePlan& plan,
                                                         const AcquireRequest& request,
                                                         const std::optional<uint64_t>& reserve_bytes,
                                                         const AcquisitionSeams& seams, const SourceNeeds& decoders) {
  if (seams.for_test.ring_geometry) return largest;
  constexpr uint64_t kRingsShareOfSpare = 2;
  const uint64_t bridged = samplesInDriversPatience(request.sample_rate_milli_hz);
  uint64_t payload = ringBytesThatHold(request.trigger ? bridged : (std::min)(request.total_samples, bridged));
  if (const auto free = seams.probe.freePhysicalBytes()) {
    const auto without_ring = heldBackFor(plan, request, std::nullopt, decoders);
    if (!without_ring) return std::unexpected(without_ring.error());
    uint64_t spare = *free;
    for (const uint64_t taken :
         {reserve_bytes.value_or(bitoscope::capture::defaultReserve(*free)), without_ring->outside_arena, plan.slotBytes(0)}) {
      spare -= (std::min)(spare, taken);
    }
    payload = (std::min)(payload, spare / kRingsShareOfSpare);
  }
  return ringShrunkTo(largest, payload);
}

std::expected<HeldBack, std::string> heldBackFor(const bitoscope::capture::CapturePlan& plan,
                                                 const AcquireRequest& request,
                                                 const std::optional<RingGeometry>& geometry,
                                                 const SourceNeeds& decoders) {
  uint64_t trigger_events = 0;
  SourceNeeds lines = decoders;
  if (request.trigger.has_value()) {
    const auto bound = boundTrigger(request);
    if (!bound) return std::unexpected(bound.error());
    trigger_events = bitoscope::trigger_row::mostKeptBytes(*bound);
    const uint64_t waiting = bitoscope::capture::oldestHitSamples(decoders.historySamples, plan.samplesPerWindow());
    addNeeds(lines, {0, bitoscope::trigger_row::mostKeptBytes(*bound, waiting) - trigger_events});
  }
  SourceNeeds kept = lines;
  addNeeds(kept, {0, trigger_events});
  auto held_back =
      bitoscope::capture::captureHeldBackBytes(plan, request.pack_workers, request.pyramid, kept.memoryBytes);
  if (!held_back) {
    return std::unexpected(std::format("could not size capture's compression scratch - nothing was started: {}",
                                       held_back.error()));
  }
  auto acquisition_held_back = acquisitionHeldBackBytes(*held_back, geometry);
  if (!acquisition_held_back) {
    return std::unexpected(std::format("could not size capture's memory - nothing was started: {}",
                                       acquisition_held_back.error()));
  }
  HeldBack sized;
  sized.outside_arena = *acquisition_held_back;
  sized.trigger_events = trigger_events;
  sized.decoder_lines = lines.memoryBytes;
  if (request.pyramid) sized.for_arena = bitoscope::capture::pyramidPlanesHeldBack(plan);
  return sized;
}

bitoscope::capture::AllocatorSettings arenaSettings(const AcquireRequest& request, const SessionRequest& session,
                                                    const AcquisitionSeams& seams) {
  bitoscope::capture::AllocatorSettings settings;
  settings.policy = session.memory_policy;
  settings.arena_block_bytes = seams.for_test.arena_block_bytes;
  settings.clearing_workers = request.clearing_workers;
  settings.clearing_threads = seams.for_test.clearing_threads;
  settings.budget.words = seams.words;
  settings.arena_cap = request.trigger.has_value() ? bitoscope::capture::ArenaCap::WholeSlotsWithRingMargin
                                                   : bitoscope::capture::ArenaCap::Plan;
  settings.end_asked = [abandon = seams.abandon, stop = seams.stop] {
    return abandon.stop_requested() || stop.stop_requested();
  };
  return settings;
}

namespace {

bitoscope::capture::AllocatorSettings singleDeviceSettings(const bitoscope::capture::CapturePlan& plan,
                                                           const AcquireRequest& request,
                                                           const SessionRequest& session,
                                                           const AcquisitionSeams& seams, const HeldBack& held_back) {
  bitoscope::capture::AllocatorSettings settings = arenaSettings(request, session, seams);
  settings.budget.explicit_budget = session.memory_budget_bytes;
  settings.budget.reserve = session.reserve_bytes;
  settings.budget.held_back = held_back.outside_arena;
  settings.budget.trigger_events_in_held_back = held_back.trigger_events;
  settings.budget.decoder_lines_in_held_back = held_back.decoder_lines;
  settings.budget.held_back_for_arena = held_back.for_arena;
  if (session.promised) {
    const bitoscope::capture::MemoryBudget promised{.bytes = session.promised->budget_bytes};
    if (const auto shape = bitoscope::capture::shapeArena(plan, promised, settings)) {
      settings.budget.promised = shape->arena_target;
    }
  }
  return settings;
}

}

std::string couldNotReserve(const std::string& why) {
  return std::format("could not reserve memory for capture - nothing was started: {}", why);
}

namespace {

constexpr uint32_t kMostClearingWorkersBesideCapture = 4;

}

std::expected<CapturePlanning, std::string> planSingleDevice(const AcquireRequest& request,
                                                             const SessionRequest& session,
                                                             const AcquisitionSeams& seams,
                                                             const SourceNeeds& decoders) {
  auto plan = planCapture(request, seams, decoders);
  if (!plan) return std::unexpected(plan.error());
  const auto largest = ringGeometryFor(request, seams);
  if (!largest) return std::unexpected(largest.error());
  auto geometry = ringBesideArena(*largest, *plan, request, session.reserve_bytes, seams, decoders);
  if (!geometry) return std::unexpected(geometry.error());
  auto held_back = heldBackFor(*plan, request, *geometry, decoders);
  if (!held_back) return std::unexpected(held_back.error());
  bitoscope::capture::AllocatorSettings settings = singleDeviceSettings(*plan, request, session, seams, *held_back);
  const bool grows = !request.trigger && session.memory_policy == bitoscope::capture::AllocationPolicy::Chunked;
  settings.commit_without_clearing = grows;
  if (grows) settings.clearing_workers = (std::min)(settings.clearing_workers, kMostClearingWorkersBesideCapture);
  auto shape = bitoscope::capture::shapeArena(*plan, seams.probe, settings);
  if (!shape) return std::unexpected(couldNotReserve(shape.error()));
  return CapturePlanning{request.pack_workers, decoders, *plan, *geometry, std::move(*held_back), std::move(settings),
                         std::move(*shape), grows};
}

std::expected<bitoscope::capture::Reservation, std::string> countedReservation(const CapturePlanning& planning) {
  auto counted = bitoscope::capture::reservationWithoutBlocks(planning.plan, planning.shape);
  if (!counted) return std::unexpected(couldNotReserve(counted.error()));
  if (counted->samplesFloor == 0) {
    return std::unexpected(couldNotReserve(bitoscope::capture::noWindowRefusal(
        planning.plan, planning.shape.budget.bytes, planning.settings.budget.words)));
  }
  return counted;
}

}
