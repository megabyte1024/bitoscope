/*
 * SPDX-License-Identifier: MIT
 */

#include "acquisition.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <stop_token>
#include <string_view>
#include <utility>

#include "arena_growth.h"
#include "asked_decoders.h"
#include "block_supply_ahead.h"
#include "bulk_ring.h"
#include "capture_planning.h"
#include "free_worker.h"
#include "heap_trim.h"
#include "la_pipe_client.h"
#include "mul_div.h"
#include "raw_capture_buffer.h"
#include "ring_pump.h"
#include "start_messages.h"
#include "triggered_window.h"

namespace bitoscope::acquisition {

using fixed_math::mulDivFloor;

using bitoscope::capture::CaptureStatus;

std::string formatCaptureId(uint64_t id) {
  char text[32];
  std::snprintf(text, sizeof text, "0x%016llx", static_cast<unsigned long long>(id));
  return text;
}

namespace detail {

namespace {

std::string describeUnanswered(std::string_view why) {
  return std::format("it is not known whether trigger had fired: {}", why);
}

std::string addedText(const std::optional<std::string>& text) {
  return text ? std::format("; {}", *text) : std::string();
}

std::string secondsOf(const TriggerTimeout& timeout) {
  return timeout.setting.empty() ? std::format("{} s", timeout.seconds)
                                 : std::format("{} s ({})", timeout.seconds, timeout.setting);
}

}

std::string describeEnd(CaptureStatus end, uint64_t inactivity_timeout_ms, std::optional<TriggerTimeout> trigger_timeout,
                        const std::optional<std::string>& unanswered,
                        const std::optional<std::string>& told_after_end) {
  switch (end) {
    case CaptureStatus::TimedOut:
      return std::format("no data for {} ms", inactivity_timeout_ms);
    case CaptureStatus::Interrupted:
      if (trigger_timeout.has_value() && unanswered.has_value()) {
        return std::format("time for trigger was over after {}, and {}", secondsOf(*trigger_timeout),
                           describeUnanswered(*unanswered));
      }
      if (trigger_timeout.has_value()) {
        return std::format("trigger did not fire within {}{}", secondsOf(*trigger_timeout), addedText(told_after_end));
      }
      return "interrupted";
    case CaptureStatus::Full:
      return "memory reserved for capture is full";
    case CaptureStatus::Stopped:
      return "stopped by user";
    case CaptureStatus::Complete:
    case CaptureStatus::Failed:
    case CaptureStatus::Running:
      break;
  }
  return "capture ended early";
}

namespace {

std::string describeCaptured(const bitoscope::capture::CaptureSummary& summary,
                             const bitoscope::capture::CapturePlan& plan, std::string_view then) {
  namespace pd = bitoscope::capture::plan_detail;
  return std::format("captured {} of {} samples ({} of {}), then {}; nothing was saved",
                     pd::withThousands(summary.stored_samples), pd::withThousands(summary.requested_samples),
                     pd::formatDuration(summary.stored_samples, plan.sampleRateMilliHz()),
                     pd::formatDuration(summary.requested_samples, plan.sampleRateMilliHz()), then);
}

}

std::string describeEarlyEnd(const bitoscope::capture::CaptureSummary& summary,
                             const bitoscope::capture::CapturePlan& plan, uint64_t inactivity_timeout_ms,
                             std::optional<TriggerTimeout> trigger_timeout,
                             const std::optional<std::string>& unanswered,
                             const std::optional<std::string>& told_after_end) {
  return describeCaptured(summary, plan,
                          describeEnd(summary.end, inactivity_timeout_ms, trigger_timeout, unanswered, told_after_end));
}

std::optional<std::string> describeUntriggeredMemory(uint64_t samples_floor,
                                                     const bitoscope::capture::CapturePlan& plan,
                                                     bool taken_as_it_grows) {
  namespace pd = bitoscope::capture::plan_detail;
  if (samples_floor >= plan.totalSamples()) return std::nullopt;
  return std::format(
      "possibly not all data will be acquired: at least {} samples ({}) fit even if nothing packs{}; more "
      "will fit as data compresses ({} samples, {} requested)",
      pd::withThousands(samples_floor), pd::formatDuration(samples_floor, plan.sampleRateMilliHz()),
      taken_as_it_grows ? ", unless memory is taken meanwhile" : "", pd::withThousands(plan.totalSamples()),
      pd::formatDuration(plan.totalSamples(), plan.sampleRateMilliHz()));
}

namespace {

std::string countOf(uint64_t n, std::string_view what) {
  return std::format("{} {}{}", bitoscope::capture::plan_detail::withThousands(n), what,
                     n == 1 ? " sample" : " samples");
}

std::expected<std::optional<AcquireWarning>, std::string> answerTriggered(
    uint64_t samples_floor, const bitoscope::trigger::TriggerRequest& spec, uint64_t trigger_lag,
    const bitoscope::capture::CapturePlan& plan, const bitoscope::capture::ProgramWords& words) {
  namespace pd = bitoscope::capture::plan_detail;
  using bitoscope::capture::TriggeredMemoryAnswer;
  const uint64_t pre = spec.pre_trigger_samples;
  const uint64_t post = spec.post_trigger_samples;
  const uint64_t rate = plan.sampleRateMilliHz();
  const bitoscope::capture::TriggeredMemoryFit fit =
      bitoscope::capture::triggeredMemoryFit(samples_floor, pre, post, plan.samplesPerWindow(),
                                              bitoscope::capture::oldestHitSamples(trigger_lag, plan.samplesPerWindow()));
  const std::string late =
      trigger_lag == 0 ? std::string()
                       : std::format(" and {} samples ({}) that arrive before decoder has answered",
                                     pd::withThousands(trigger_lag), pd::formatDuration(trigger_lag, rate));
  switch (fit.answer) {
    case TriggeredMemoryAnswer::kRun:
      return std::nullopt;
    case TriggeredMemoryAnswer::kRefuse:
      return std::unexpected(std::format(
          "could not reserve memory for triggered capture - nothing was started: "
          "memory for capture cannot hold pre-trigger history and trigger sample "
          "even if nothing packs: while trigger is awaited history is kept as whole raw "
          "windows, and with {} ({}){} it can need up to {} per channel ({}), depending on where "
          "trigger falls in its {}-sample window, and {} ({}) fit; {}",
          countOf(pre, "pre-trigger"), pd::formatDuration(pre, rate), late,
          std::format("{} samples", pd::withThousands(fit.needed_samples)), pd::formatDuration(fit.needed_samples, rate),
          pd::withThousands(plan.samplesPerWindow()), std::format("{} samples", pd::withThousands(fit.usable_samples)),
          pd::formatDuration(fit.usable_samples, rate),
          bitoscope::capture::useOneOrFreeMemory(
              {words.shorter_pre_trigger, words.lower_rate, words.fewer_channels, words.larger_budget})));
    case TriggeredMemoryAnswer::kWarn:
      break;
  }
  const std::string floor =
      std::format("{} ({})", countOf(fit.post_floor, "post-trigger"), pd::formatDuration(fit.post_floor, rate));
  const std::string held = pre == 0 ? std::format("at least {}", floor)
                                    : std::format("all {} ({}) and at least {}", countOf(pre, "pre-trigger"),
                                                  pd::formatDuration(pre, rate), floor);
  return AcquireWarning{AcquireWarning::Kind::Floor,
                        std::format("possibly not all data will be acquired: {} fit even if nothing packs; more will fit as "
                                    "data compresses ({}, {} requested)",
                                    held, countOf(post, "post-trigger"), pd::formatDuration(post, rate)),
                        fit.post_floor};
}

std::expected<std::optional<AcquireWarning>, std::string> answerFromFloor(
    const bitoscope::capture::Reservation& reservation, const std::optional<bitoscope::trigger::TriggerRequest>& trigger,
    uint64_t trigger_lag, bool taken_as_it_grows, const bitoscope::capture::ProgramWords& words) {
  if (trigger) {
    return answerTriggered(bitoscope::capture::historyRingSamples(reservation), *trigger, trigger_lag, reservation.plan,
                           words);
  }
  auto floor = describeUntriggeredMemory(reservation.samplesFloor, reservation.plan, taken_as_it_grows);
  if (!floor) return std::nullopt;
  return AcquireWarning{AcquireWarning::Kind::Floor, std::move(*floor), reservation.samplesFloor};
}

uint64_t samplesThatSurelyFit(const std::expected<CapturePlanning, std::string>& planning, const AcquireRequest& request,
                              const AcquisitionSeams& seams) {
  if (!planning) return 0;
  const auto counted = countedReservation(*planning);
  if (!counted) return 0;
  const auto answer = answerFromFloor(*counted, request.trigger, planning->decoders.historySamples,
                                      planning->taken_as_it_grows, seams.words);
  if (!answer) return 0;
  if (*answer) return (*answer)->floor_samples.value_or(0);
  return request.trigger ? request.trigger->post_trigger_samples : request.total_samples;
}

std::expected<CapturePlanning, std::string> planWithPackersThatFit(const AcquireRequest& request,
                                                                   const SessionRequest& session,
                                                                   const AcquisitionSeams& seams,
                                                                   const trigger_items::SourceNeeds& decoders) {
  const auto planWith = [&](uint32_t pack_workers) {
    AcquireRequest with = request;
    with.pack_workers = pack_workers;
    return planSingleDevice(with, session, seams, decoders);
  };
  const uint32_t most = session.promised ? session.promised->pack_workers : request.pack_workers;
  auto with_most = planWith(most);
  if (most <= kMinPackWorkers) return with_most;
  auto with_fewest = planWith(kMinPackWorkers);
  const auto keepsPromise = [](const auto& planning) {
    return planning && planning->settings.budget.promised == planning->shape.arena_target;
  };
  if (keepsPromise(with_fewest) && !keepsPromise(with_most)) return with_fewest;
  const uint64_t fewest_leave = samplesThatSurelyFit(with_fewest, request, seams);
  const uint64_t enough = (std::max)(uint64_t{1}, fewest_leave - fewest_leave / 4);
  return samplesThatSurelyFit(with_most, request, seams) >= enough ? with_most : with_fewest;
}

}

std::expected<bitoscope::capture::Shortfall, std::string> describeShortfall(
    const bitoscope::capture::CaptureSummary& summary, const bitoscope::capture::CaptureSession& capture,
    const std::optional<bitoscope::trigger::TriggerRequest>& trigger) {
  bitoscope::capture::Shortfall shortfall;
  shortfall.reason = summary.end == CaptureStatus::Stopped ? bitoscope::capture::ShortReason::StoppedByUser
                                                           : bitoscope::capture::ShortReason::Memory;
  shortfall.requested_samples = summary.requested_samples;
  shortfall.stored_samples = summary.stored_samples;
  if (trigger.has_value()) {
    const uint64_t pre = trigger->pre_trigger_samples;
    const uint64_t count = capture.captureExtent().count;
    if (count < pre) {
      return std::unexpected(std::format(
          "kept capture does not hold its whole pre-trigger range: it holds {} samples, "
          "less than {} samples asked for before trigger",
          count, pre));
    }
    shortfall.requested_post_trigger_samples = trigger->post_trigger_samples;
    shortfall.stored_post_trigger_samples = count - pre;
  }
  return shortfall;
}

namespace {

std::string describeTally(const bitoscope::capture::CaptureSession& capture, uint64_t capture_id) {
  return std::format(" (capture id {}; {} chunk(s) of this capture arrived, {} of another capture ignored)",
                     formatCaptureId(capture_id), capture.chunksReceived(), capture.foreignChunks());
}

struct AttemptError {
  std::optional<bitoscope::capture::FailureKind> kind;
  uint64_t lost_samples = 0;
  std::string message;
  bool no_data = false;
  bool source_before_first_chunk = false;
  std::string source_message{};
  bool device_lost = false;

  bool isStartUpLoss() const { return kind == bitoscope::capture::FailureKind::StartUpLoss; }
  bool isRetryable() const { return !device_lost && (isStartUpLoss() || no_data || source_before_first_chunk); }
};

std::string describeLostStart(const AttemptError& error, uint64_t inactivity_timeout_ms) {
  if (error.source_before_first_chunk) {
    const bool ended = error.kind == bitoscope::capture::FailureKind::EndedEarly;
    return std::format(
        "{}{}",
        ended ? "driver ended stream before its first chunk - " : "driver failed capture before its first chunk - ",
        error.source_message);
  }
  if (error.no_data) {
    return std::format("no data arrived within {} ms of start", inactivity_timeout_ms);
  }
  return std::format("{} samples missing at start", error.lost_samples);
}

Progress progressOf(const bitoscope::capture::CaptureSession& capture, const AttemptRing& ring,
                    const std::optional<bitoscope::trigger::TriggerRequest>& trigger) {
  const bitoscope::capture::CaptureProgress progress = capture.progress();
  Progress figures;
  figures.arrived_samples = progress.arrived_samples;
  figures.stored_samples = progress.stored_samples;
  figures.requested_samples = progress.requested_samples;
  figures.memory_used_bytes = progress.memory_used_bytes;
  figures.memory_bytes = progress.memory_bytes;
  figures.ring_slots_in_use = ring.slotsInUse();
  figures.ring_slots = ring.slotCount();
  figures.triggered = trigger.has_value();
  figures.counts = progress.counts;
  if (progress.armed) {
    figures.armed = Progress::Armed{progress.armed_ms, progress.history_complete,
                                    trigger.has_value() ? trigger->timeout_s : 0};
  }
  return figures;
}

std::string describeDriverEnd(bitoscope::capture::CaptureSession& capture, const bitoscope::capture::CapturePlan& plan,
                              uint64_t inactivity_timeout_ms, CaptureStatus before, const std::string& driver_end) {
  std::string then = driver_end;
  if (const auto failure = capture.failure(); failure && failure->kind != bitoscope::capture::FailureKind::EndedEarly) {
    then = std::format("{}, and {}", failure->message, driver_end);
  } else if (before == CaptureStatus::TimedOut) {
    then = std::format("{}, and {}", describeEnd(before, inactivity_timeout_ms), driver_end);
  }
  const auto summary = capture.finish();
  return summary ? describeCaptured(*summary, plan, then) : std::format("capture failed and nothing was saved - {}", then);
}

bool driverHasEnded(const SessionDevice& device) noexcept {
  try {
    return device.driver_closed && device.driver_closed().has_value();
  } catch (...) {
    return true;
  }
}

class UserRequests {
 public:
  UserRequests(const AcquisitionSeams& seams, const SessionDevice& device, bitoscope::capture::CaptureSession& capture)
      : abandon_(seams.abandon, [&capture] { capture.requestStop(); }),
        stop_(seams.stop, [&capture, &device] {
          if (!driverHasEnded(device)) capture.requestKeepStop();
        }) {}

 private:
  std::stop_callback<std::function<void()>> abandon_;
  std::stop_callback<std::function<void()>> stop_;
};

struct DeviceRun {
  const SessionDevice* dev = nullptr;
  uint32_t index = 0;
  std::optional<bitoscope::capture::CapturePlan> plan;
  AskedDecoders decoders;
  trigger_items::SourceNeeds needs;
  std::optional<bitoscope::host::pipe::LaAcquisitionClient> la;
  RingGeometry ring_geometry;
  uint32_t pack_workers = 0;
  bitoscope::host::pipe::CaptureRequest request;
  HeldBack held_back;
  std::optional<bitoscope::capture::Reservation> reservation;
  std::shared_ptr<bitoscope::capture::ArenaMemory> memory;
  std::optional<bitoscope::capture::ArenaGrowth> growth;
  std::vector<AcquireWarning> warnings;
  std::shared_ptr<bitoscope::capture::CaptureSession> capture;
  std::unique_ptr<UserRequests> requests;
  std::unique_ptr<AttemptRing> ring;
  bool running = false;
  bool owes_stop = false;
  bool progress_given = false;
  uint64_t last_progress_ms = 0;
  std::optional<uint32_t> stopped_for;
  std::string stopped_for_id;
  std::optional<std::string> gone;
  std::optional<uint64_t> slots_left_by_driver;
  std::optional<std::string> not_stopped;
  std::optional<AcquireResult> result;

  const std::string& id() const { return dev->device.driver_device_id; }
  const std::optional<bitoscope::trigger::TriggerRequest>& trigger() const { return dev->request.trigger; }
};

struct SessionContext {
  const AcquisitionSeams& seams;
  AcquisitionEvents& events;
  bool keep_on_memory_full = true;
};

void attach(const AcquisitionSeams& seams, std::shared_ptr<bitoscope::capture::CaptureSession> target) {
  if (seams.on_session) seams.on_session(std::move(target));
}

void endRing(SessionContext& ctx, DeviceRun& run) {
  if (!run.ring) return;
  run.ring->end();
  if (run.memory) run.memory->holdsRing(0);
  ctx.events.ringPeak(run.index, run.ring->peakSlotsInUse(), run.ring->slotCount());
  run.ring.reset();
}

std::expected<void, std::string> stopDevice(DeviceRun& run) {
  auto stopped = run.la->stop();
  run.owes_stop = false;
  return stopped;
}

class StopOnThrow {
 public:
  explicit StopOnThrow(std::vector<DeviceRun>& runs) : runs_(runs) {}
  StopOnThrow(const StopOnThrow&) = delete;
  StopOnThrow& operator=(const StopOnThrow&) = delete;
  ~StopOnThrow() {
    if (std::uncaught_exceptions() == thrown_before_) return;
    for (DeviceRun& run : runs_) giveUp(run);
  }

 private:
  static void giveUp(DeviceRun& run) noexcept {
    run.requests.reset();
    if (run.capture) run.capture->requestStop();
    try {
      if (run.owes_stop && !run.gone) (void)stopDevice(run);
    } catch (...) {
    }
    run.ring.reset();
  }

  std::vector<DeviceRun>& runs_;
  const int thrown_before_ = std::uncaught_exceptions();
};

std::optional<std::string> driverGone(const DeviceRun& run) {
  return run.dev->driver_closed ? run.dev->driver_closed() : std::nullopt;
}

void hearDriverEnd(DeviceRun& run) {
  if (!run.gone) {
    run.gone = driverGone(run);
    if (run.gone) run.slots_left_by_driver = run.ring->slotsWritten();
  }
  if (run.slots_left_by_driver && run.ring->slotsRead() >= *run.slots_left_by_driver) {
    run.slots_left_by_driver.reset();
    run.capture->sourceEnded();
  }
}

void endDecoders(DeviceRun& run, bitoscope::capture::CaptureSession& capture) {
  const bool used = capture.triggerSourcesUsed();
  capture.letTriggerSourcesGo();
  if (used) run.decoders.letGo();
}

std::expected<void, std::string> renewDecoders(DeviceRun& run, const AcquisitionSeams& seams) {
  if (!run.decoders.empty() || run.needs.historySamples == 0) return {};
  auto asked = AskedDecoders::ask(run.dev->request, seams);
  if (!asked) return std::unexpected(asked.error());
  run.decoders = std::move(*asked);
  if (auto checked = run.decoders.waitChecked(seams); !checked) return std::unexpected(checked.error());
  return run.decoders.start(seams);
}

std::expected<void, std::string> prepareDevice(DeviceRun& run, const AcquisitionSeams& seams) {
  const AcquireRequest& req = run.dev->request;
  auto plan = planCapture(req, seams, run.needs);
  if (!plan) return std::unexpected(plan.error());
  run.plan = *plan;

  auto la = makeLaClient(run.dev->device, run.dev->transport, seams.for_test.min_la_version);
  if (!la) return std::unexpected(la.error());
  run.la.emplace(std::move(*la));

  if (auto ring_ok = requireBulkRing(run.dev->device, *run.la); !ring_ok) return std::unexpected(ring_ok.error());
  auto geometry = ringGeometryFor(req, seams);
  if (!geometry) return std::unexpected(geometry.error());
  run.ring_geometry = *geometry;
  run.pack_workers = req.pack_workers;
  const uint64_t first_id = seams.new_capture_id ? seams.new_capture_id() : uint64_t{0};
  if (first_id == 0) return std::unexpected(noCaptureIdMessage());
  run.request = bitoscope::host::pipe::CaptureRequest{
      .sample_rate_milli_hz = req.sample_rate_milli_hz,
      .channel_mask = req.channel_mask,
      .sample_limit = req.trigger.has_value() ? uint64_t{0} : req.total_samples,
      .mode = ipc::la::AcquisitionMode::streaming,
      .capture_id = first_id};
  if (auto checked = run.la->check(run.request); !checked) {
    return std::unexpected(couldNotStartCapture(run.id(), checked.error()));
  }

  return {};
}

std::expected<void, std::string> sizeHeldBack(DeviceRun& run, const SessionRequest& session,
                                              const AcquisitionSeams& seams) {
  const auto geometry = ringBesideArena(run.ring_geometry, *run.plan, run.dev->request, session.reserve_bytes, seams,
                                        run.needs);
  if (!geometry) return std::unexpected(geometry.error());
  run.ring_geometry = *geometry;
  auto held_back = heldBackFor(*run.plan, run.dev->request, run.ring_geometry, run.needs);
  if (!held_back) return std::unexpected(held_back.error());
  run.held_back = std::move(*held_back);
  return {};
}

std::expected<void, std::string> answerMemory(DeviceRun& run, const AcquisitionSeams& seams) {
  const bitoscope::capture::Reservation& reservation = *run.reservation;
  auto floor = answerFromFloor(reservation, run.trigger(), run.needs.historySamples, run.growth.has_value(), seams.words);
  if (!floor) return std::unexpected(std::move(floor.error()));
  for (const std::string& warning : reservation.warnings) {
    run.warnings.push_back(AcquireWarning{AcquireWarning::Kind::Memory, warning, std::nullopt});
  }
  if (*floor) run.warnings.push_back(std::move(**floor));
  return {};
}

std::expected<void, std::string> reserveAlone(DeviceRun& run, const SessionRequest& session,
                                              const AcquisitionSeams& seams) {
  const auto planning = planWithPackersThatFit(run.dev->request, session, seams, run.needs);
  if (!planning) return std::unexpected(planning.error());
  const bitoscope::capture::ArenaShape& shape = planning->shape;
  run.ring_geometry = planning->ring_geometry;
  run.pack_workers = planning->pack_workers;
  const auto tellPlanned = [&](std::shared_ptr<bitoscope::capture::ArenaMemory> memory) {
    run.memory = std::move(memory);
    if (seams.on_memory_planned) seams.on_memory_planned(run.memory);
  };
  if (!planning->taken_as_it_grows) {
    tellPlanned(std::make_shared<bitoscope::capture::ArenaMemory>(shape.budget, shape.arena_target));
    auto taken = bitoscope::capture::takeArena(planning->plan, shape, *run.memory, seams.probe, seams.blocks,
                                               planning->settings);
    if (!taken) return std::unexpected(couldNotReserve(taken.error()));
    run.reservation.emplace(std::move(*taken));
    return answerMemory(run, seams);
  }
  auto counted = countedReservation(*planning);
  if (!counted) return std::unexpected(std::move(counted.error()));
  run.growth.emplace(seams.probe, seams.blocks, planning->settings, shape.budget, shape.arena_target);
  tellPlanned(run.growth->memory());
  auto first = run.growth->supply(0, counted->blockSize(0), planning->settings.end_asked);
  if (!first) return std::unexpected(couldNotReserve(first.error().why));
  counted->blocks[0] = std::move(*first);
  run.reservation.emplace(std::move(*counted));
  return answerMemory(run, seams);
}

std::chrono::milliseconds blockWait(const DeviceRun& run, const AcquisitionSeams& seams) {
  if (seams.for_test.block_wait) return *seams.for_test.block_wait;
  constexpr uint64_t kBitsPerByte = 8;
  constexpr uint64_t kMilli = 1000;
  const uint64_t ring_bytes = uint64_t{run.ring_geometry.slot_count} * run.ring_geometry.slot_payload_bytes;
  const uint64_t channel_milli_hz = uint64_t{run.plan->channels()} * run.plan->sampleRateMilliHz();
  const uint64_t slack_ms = channel_milli_hz == 0
                                ? seams.inactivity_timeout_ms
                                : mulDivFloor(ring_bytes, kBitsPerByte * kMilli * kMilli, channel_milli_hz);
  constexpr uint64_t kEnoughForSourceThatWaits = kPollMs;
  const uint64_t waited = (std::min)((std::max)(slack_ms, kEnoughForSourceThatWaits), seams.inactivity_timeout_ms);
  return std::chrono::milliseconds(waited);
}

std::expected<bitoscope::capture::Reservation, std::string> takeShare(const DeviceRun& run, const SessionRequest& session,
                                                                     const AcquisitionSeams& seams, uint64_t share,
                                                                     bitoscope::capture::ArenaMemory& memory) {
  using bitoscope::capture::plan_detail::withThousands;
  const auto free = seams.probe.freePhysicalBytes();
  if (!free) return std::unexpected(free.error());
  bitoscope::capture::MemoryBudget budget;
  budget.bytes = (std::min)(share, memory.mayTake(*free));
  const bitoscope::capture::AllocatorSettings settings = arenaSettings(run.dev->request, session, seams);
  const auto shape = bitoscope::capture::shapeArena(*run.plan, budget, settings);
  if (!shape) return std::unexpected(shape.error());
  auto reservation = bitoscope::capture::takeArena(*run.plan, *shape, memory, seams.probe, seams.blocks, settings);
  if (reservation && budget.bytes < share) {
    reservation->warnings.insert(reservation->warnings.begin(),
                                 std::format("free RAM fell after session's memory was planned: this device's share of "
                                             "{} bytes is cut to {} bytes",
                                             withThousands(share), withThousands(budget.bytes)));
  }
  return reservation;
}

template <typename Named>
std::expected<void, std::string> reserveMemory(std::vector<DeviceRun>& runs, const SessionRequest& session,
                                               const AcquisitionSeams& seams, const Named& named) {
  if (runs.size() == 1) return reserveAlone(runs[0], session, seams);
  for (DeviceRun& run : runs) {
    if (auto sized = sizeHeldBack(run, session, seams); !sized) return std::unexpected(named(run, sized.error()));
  }
  uint64_t held_back = 0;
  uint64_t total_rate = 0;
  for (const DeviceRun& run : runs) {
    held_back = held_back > bitoscope::capture::plan_detail::kMaxU64 - run.held_back.outside_arena
                    ? bitoscope::capture::plan_detail::kMaxU64
                    : held_back + run.held_back.outside_arena;
    total_rate += uint64_t{run.plan->channels()} * run.plan->sampleRateMilliHz();
  }
  bitoscope::capture::BudgetSettings budget_settings;
  budget_settings.explicit_budget = session.memory_budget_bytes;
  budget_settings.reserve = session.reserve_bytes;
  budget_settings.held_back = held_back;
  budget_settings.words = seams.words;
  for (const DeviceRun& run : runs) {
    budget_settings.trigger_events_in_held_back += run.held_back.trigger_events;
    budget_settings.decoder_lines_in_held_back += run.held_back.decoder_lines;
  }
  budget_settings.held_back_for_arena = [&runs, total_rate](uint64_t budget_bytes) {
    uint64_t sum = 0;
    for (const DeviceRun& run : runs) {
      if (!run.held_back.for_arena) continue;
      const uint64_t rate = uint64_t{run.plan->channels()} * run.plan->sampleRateMilliHz();
      const uint64_t planes = run.held_back.for_arena(mulDivFloor(budget_bytes, rate, total_rate));
      sum = planes > bitoscope::capture::plan_detail::kMaxU64 - sum ? bitoscope::capture::plan_detail::kMaxU64
                                                                     : sum + planes;
    }
    return sum;
  };
  auto budget = bitoscope::capture::computeBudget(seams.probe, budget_settings);
  if (!budget) {
    return std::unexpected(std::format("could not reserve memory for session - nothing was started: {}",
                                       budget.error()));
  }
  bitoscope::capture::ArenaMemory memory(*budget, budget->bytes);
  for (DeviceRun& run : runs) {
    const uint64_t rate = uint64_t{run.plan->channels()} * run.plan->sampleRateMilliHz();
    const uint64_t share = mulDivFloor(budget->bytes, rate, total_rate);
    auto reservation = takeShare(run, session, seams, share, memory);
    if (!reservation) {
      return std::unexpected(named(run, std::format("could not reserve memory for capture (share of {} bytes of "
                                                    "session's {}) - nothing was started: {}",
                                                    bitoscope::capture::plan_detail::withThousands(share),
                                                    bitoscope::capture::plan_detail::withThousands(budget->bytes),
                                                    reservation.error())));
    }
    run.reservation.emplace(std::move(*reservation));
    if (auto answered = answerMemory(run, seams); !answered) return std::unexpected(named(run, answered.error()));
  }
  return {};
}

std::expected<void, AttemptError> startAttempt(SessionContext& ctx, DeviceRun& run) {
  const AcquisitionSeams& seams = ctx.seams;
  const auto fail = [](std::string message) {
    return std::unexpected(AttemptError{std::nullopt, 0, std::move(message)});
  };
  const std::string& id = run.id();
  auto buffer = bitoscope::capture::RawCaptureBuffer::create(std::move(*run.reservation), run.dev->request.pyramid);
  if (!buffer) return fail(std::format("could not set up capture buffer: {}", buffer.error()));
  bitoscope::capture::SessionConfig config;
  config.inactivity_timeout_ms = seams.inactivity_timeout_ms;
  config.now_ms = seams.now_ms;
  config.capture_id = run.request.capture_id;
  config.driver_device_id = id;
  config.trigger = run.trigger();
  config.device_channels = capturedChannels(run.dev->request.channel_mask);
  config.trigger_lag_samples = run.needs.historySamples;
  config.trigger_sources = run.decoders.sources();
  config.trigger_kept_bytes_for_test = seams.for_test.trigger_kept_bytes;
  config.pack_workers = run.pack_workers;
  config.live_tail = run.dev->request.live_tail;
  config.memory = run.memory;
  if (run.growth) {
    config.block_supply = std::make_shared<bitoscope::capture::BlockSupplyAhead>(*run.growth, blockWait(run, seams),
                                                                                 seams.for_test.clearing_threads);
  }
  auto made = bitoscope::capture::CaptureSession::create(std::move(*buffer), std::move(config));
  if (!made) return fail(std::format("could not set up capture session: {}", made.error()));
  std::shared_ptr<bitoscope::capture::CaptureSession> capture =
      bitoscope::free_worker::sharedFreedElsewhere(std::move(*made));
  attach(seams, capture);
  auto requests = std::make_unique<UserRequests>(seams, *run.dev, *capture);

  bitoscope::host::pipe::CaptureRequest start_request = run.request;
  auto made_ring = AttemptRing::start(seams.create_ring, run.ring_geometry, run.request.capture_id, capture);
  if (!made_ring) {
    attach(seams, nullptr);
    return fail(couldNotSetUpRing(id, made_ring.error()));
  }
  std::unique_ptr<AttemptRing> ring = std::move(*made_ring);
  start_request.bulk_ring_name = ring->name();

  run.owes_stop = true;
  if (auto started = run.la->start(start_request); !started) {
    run.owes_stop = false;
    ring.reset();
    attach(seams, nullptr);
    return fail(couldNotStartCapture(id, started.error()));
  }
  run.capture = std::move(capture);
  run.requests = std::move(requests);
  run.ring = std::move(ring);
  run.capture->deviceStarted();
  run.ring->removeNames();
  ctx.events.started(run.index, id, run.request.capture_id);
  if (run.memory) run.memory->holdsRing(ringMappingBytes(run.ring_geometry).value_or(0));
  run.running = true;
  run.progress_given = false;
  run.last_progress_ms = 0;
  return {};
}

bool isKept(CaptureStatus end, bool keep_on_memory_full) {
  return end == CaptureStatus::Complete || end == CaptureStatus::Stopped ||
         (end == CaptureStatus::Full && keep_on_memory_full);
}

std::expected<AcquireResult, AttemptError> finishAttempt(SessionContext& ctx, DeviceRun& run) {
  const AcquisitionSeams& seams = ctx.seams;
  AcquisitionEvents& events = ctx.events;
  const std::string& id = run.id();
  const auto fail = [](std::string message) {
    return std::unexpected(AttemptError{std::nullopt, 0, std::move(message)});
  };
  run.running = false;
  std::shared_ptr<bitoscope::capture::CaptureSession> capture = std::move(run.capture);
  const std::unique_ptr<UserRequests> requests = std::move(run.requests);
  const uint64_t capture_id = run.request.capture_id;
  const bitoscope::capture::CapturePlan& plan = *run.plan;
  const std::optional<bitoscope::trigger::TriggerRequest>& trigger = run.trigger();

  const CaptureStatus before = capture->status();
  if (!run.gone) run.gone = driverGone(run);
  const std::expected<void, std::string> stopped = run.gone ? std::expected<void, std::string>() : stopDevice(run);
  endRing(ctx, run);
  endDecoders(run, *capture);
  const bool end_may_show_only_now = !stopped;
  if (end_may_show_only_now) run.gone = driverGone(run);
  if (stopped && !run.gone) {
    events.stopped(run.index);
  } else if (!run.gone) {
    run.not_stopped = mayStillBeRunning(id, stopped.error());
  } else if (isKept(before, ctx.keep_on_memory_full) || isKept(capture->status(), ctx.keep_on_memory_full)) {
    run.not_stopped = stopNotConfirmed(id, *run.gone);
  } else {
    attach(seams, nullptr);
    return fail(describeDriverEnd(*capture, plan, seams.inactivity_timeout_ms, before, *run.gone));
  }

  if (const auto failure = capture->failure()) {
    attach(seams, nullptr);
    (void)capture->finish();
    AttemptError error{failure->kind, failure->lost_samples,
                       std::format("capture failed and nothing was saved - {}{}", failure->message,
                                   describeTally(*capture, capture_id))};
    using bitoscope::capture::FailureKind;
    if ((failure->kind == FailureKind::Dropped || failure->kind == FailureKind::EndedEarly) &&
        capture->chunksReceived() == 0) {
      error.source_before_first_chunk = true;
      error.source_message = failure->message;
    }
    if (const auto lost = run.dev->device_lost ? run.dev->device_lost() : std::nullopt) {
      error.device_lost = true;
      if (error.message.find(*lost) == std::string::npos) error.message += std::format(" (device is gone: {})", *lost);
    }
    if (error.isRetryable()) {
      auto returned = capture->releaseReservation();
      if (!returned) return fail(std::format("could not reuse capture memory: {}", returned.error()));
      run.reservation = std::move(*returned);
    }
    return std::unexpected(std::move(error));
  }

  attach(seams, nullptr);
  auto summary = capture->finish();
  if (!summary) return fail(std::format("could not finish capture: {}", summary.error()));
  if (trigger.has_value()) events.stepCounts(run.index, capture->progress().counts);
  if (const auto failure = capture->failure()) {
    return fail(std::format("capture failed and nothing was saved - {}{}", failure->message,
                            describeTally(*capture, capture_id)));
  }

  const CaptureStatus ended_as = summary->end;
  if (!isKept(ended_as, ctx.keep_on_memory_full)) {
    const std::optional<TriggerTimeout> trigger_timeout =
        (trigger.has_value() && capture->triggerTimedOut())
            ? std::optional<TriggerTimeout>({trigger->timeout_s, seams.words.trigger_timeout})
            : std::nullopt;
    AttemptError error{std::nullopt, 0,
                       describeEarlyEnd(*summary, plan, seams.inactivity_timeout_ms, trigger_timeout,
                                        capture->triggerUnanswered(), capture->triggerToldAfterEnd()) +
                           describeTally(*capture, capture_id)};
    error.no_data = capture->timedOutBeforeFirstChunk();
    if (const auto lost = run.dev->device_lost ? run.dev->device_lost() : std::nullopt) {
      error.device_lost = true;
      error.message += std::format(" (device is gone: {})", *lost);
    }
    if (error.isRetryable()) {
      auto returned = capture->releaseReservation();
      if (!returned) return fail(std::format("could not reuse capture memory: {}", returned.error()));
      run.reservation = std::move(*returned);
    }
    return std::unexpected(std::move(error));
  }

  AcquireResult result;
  if (ended_as != CaptureStatus::Complete) {
    if (ended_as == CaptureStatus::Stopped && summary->stored_samples == 0) {
      if (run.stopped_for) {
        const char* why = trigger.has_value()                ? "its trigger had not fired"
                          : capture->chunksReceived() == 0 ? "no data had arrived from it"
                                                             : "none of it had been stored yet";
        return fail(std::format("capture failed and nothing was saved - memory of device '{}' filled before this "
                                "device stored anything ({}){}", run.stopped_for_id, why,
                                describeTally(*capture, capture_id)));
      }
      events.stoppedEmpty();
      const auto unanswered = capture->triggerUnanswered();
      const std::string why = unanswered            ? detail::describeUnanswered(*unanswered)
                              : trigger.has_value() ? std::format("trigger that had not fired has nothing to keep{}",
                                                                  detail::addedText(capture->triggerToldAfterEnd()))
                                                    : "no samples had arrived yet";
      return fail(std::format("stopped by user before anything was captured ({}); nothing was saved{}", why,
                              describeTally(*capture, capture_id)));
    }
    if (summary->stored_samples == 0) {
      return fail(describeEarlyEnd(*summary, plan, seams.inactivity_timeout_ms) + describeTally(*capture, capture_id));
    }
    auto shortfall = describeShortfall(*summary, *capture, trigger);
    if (!shortfall) return fail(shortfall.error() + describeTally(*capture, capture_id));
    if (run.stopped_for && ended_as == CaptureStatus::Stopped) {
      shortfall->reason = bitoscope::capture::ShortReason::StoppedWithSession;
      shortfall->memory_full_device = *run.stopped_for;
    }
    result.shortfall = *shortfall;
  } else if (summary->shortfall_samples != 0) {
    return fail(describeEarlyEnd(*summary, plan, seams.inactivity_timeout_ms) + describeTally(*capture, capture_id));
  }

  result.summary = *summary;
  result.session = std::move(capture);
  result.device = id;
  result.properties = run.dev->request.properties;
  result.other_facet_properties = run.dev->request.other_facet_properties;
  if (trigger.has_value()) {
    result.trigger_row = trigger->row;
    result.requested_pre_trigger_samples = trigger->pre_trigger_samples;
    result.requested_post_trigger_samples = trigger->post_trigger_samples;
    result.requested_samples = trigger->pre_trigger_samples + trigger->post_trigger_samples;
  } else {
    result.requested_samples = plan.totalSamples();
  }
  return result;
}

std::string describeStored(const bitoscope::capture::CaptureProgress& progress) {
  return std::format("{} of {} samples stored", progress.stored_samples, progress.requested_samples);
}

std::unexpected<std::string> failSession(SessionContext& ctx, std::vector<DeviceRun>& runs, std::string message) {
  const bool several = runs.size() > 1;
  for (DeviceRun& run : runs) {
    if (!run.running) {
      if (run.result && several) {
        using bitoscope::capture::ShortReason;
        const auto& shortfall = run.result->shortfall;
        const char* how = !shortfall                                     ? "had completed"
                          : shortfall->reason == ShortReason::Memory     ? "had filled its memory"
                          : shortfall->reason == ShortReason::StoppedByUser ? "had been stopped by user"
                                                                            : "had stopped with session";
        message += std::format("; device '{}' {} and was discarded: {}", run.id(), how,
                               describeStored(run.result->session->progress()));
      }
      if (run.not_stopped) message += std::format("; {}", *run.not_stopped);
      continue;
    }
    run.running = false;
    std::shared_ptr<bitoscope::capture::CaptureSession> capture = std::move(run.capture);
    run.requests.reset();
    capture->requestStop();
    ctx.events.waitEnded(run.index);
    const auto stopped = stopDevice(run);
    endRing(ctx, run);
    endDecoders(run, *capture);
    if (stopped) ctx.events.stopped(run.index);
    attach(ctx.seams, nullptr);
    (void)capture->finish();
    if (several) {
      message += std::format("; device '{}' stopped and discarded: {}{}", run.id(), describeStored(capture->progress()),
                             describeTally(*capture, run.request.capture_id));
    }
    if (!stopped) {
      if (const auto ended = driverGone(run)) {
        message += std::format("; on '{}' {}", run.id(), *ended);
      } else {
        message += std::format("; {}", mayStillBeRunning(run.id(), stopped.error()));
      }
    }
  }
  return std::unexpected(std::move(message));
}

std::expected<void, std::string> stopForRestart(SessionContext& ctx, DeviceRun& run) {
  run.running = false;
  std::shared_ptr<bitoscope::capture::CaptureSession> capture = std::move(run.capture);
  const std::unique_ptr<UserRequests> requests = std::move(run.requests);
  const uint64_t capture_id = run.request.capture_id;
  const CaptureStatus before = capture->status();
  capture->requestStop();
  ctx.events.waitEnded(run.index);
  const auto driverEnded = [&](const std::string& reason) {
    return std::unexpected(describeDriverEnd(*capture, *run.plan, ctx.seams.inactivity_timeout_ms, before, reason));
  };
  if (const auto gone = driverGone(run)) {
    endRing(ctx, run);
    endDecoders(run, *capture);
    attach(ctx.seams, nullptr);
    return driverEnded(*gone);
  }
  const auto stopped = stopDevice(run);
  endRing(ctx, run);
  endDecoders(run, *capture);
  attach(ctx.seams, nullptr);
  if (!stopped) {
    if (const auto ended = driverGone(run)) return driverEnded(*ended);
    (void)capture->finish();
    run.not_stopped = mayStillBeRunning(run.id(), stopped.error());
    return {};
  }
  ctx.events.stopped(run.index);
  if (auto finished = capture->finish(); !finished) {
    return std::unexpected(std::format("could not finish capture: {}", finished.error()));
  }
  if (const auto failure = capture->failure()) {
    using bitoscope::capture::FailureKind;
    const bool before_first_chunk =
        failure->kind == FailureKind::StartUpLoss ||
        ((failure->kind == FailureKind::Dropped || failure->kind == FailureKind::EndedEarly) &&
         capture->chunksReceived() == 0);
    if (!before_first_chunk) {
      return std::unexpected(std::format("capture failed and nothing was saved - {}{}", failure->message,
                                         describeTally(*capture, capture_id)));
    }
  }
  auto returned = capture->releaseReservation();
  if (!returned) return std::unexpected(std::format("could not reuse capture memory: {}", returned.error()));
  run.reservation = std::move(*returned);
  return {};
}

std::expected<void, std::string> reclaimForRestart(DeviceRun& run) {
  const auto ended = std::exchange(run.result, std::nullopt);
  auto returned = ended->session->releaseReservation();
  if (!returned) return std::unexpected(std::format("could not reuse capture memory: {}", returned.error()));
  run.reservation = std::move(*returned);
  return {};
}

struct LostStart {
  DeviceRun* run = nullptr;
  AttemptError error;
  std::string lost;
};

void stopWithSession(DeviceRun& run, const DeviceRun& full, const AcquisitionSeams& seams) {
  if (run.stopped_for || run.gone || seams.abandon.stop_requested() || seams.stop.stop_requested()) return;
  run.stopped_for = full.index;
  run.stopped_for_id = full.id();
  run.capture->requestSessionStop();
}

std::expected<SessionResult, std::string> runSessionBody(std::span<const SessionDevice> devices,
                                                         const SessionRequest& session, const AcquisitionSeams& seams,
                                                         AcquisitionEvents& events) {
  if (devices.empty()) return std::unexpected("session needs at least one device");
  const bool several = devices.size() > 1;
  const auto named = [several](const DeviceRun& run, std::string message) {
    return several ? std::format("device '{}': {}", run.id(), message) : message;
  };
  std::vector<DeviceRun> runs(devices.size());
  for (size_t i = 0; i < devices.size(); ++i) {
    runs[i].dev = &devices[i];
    runs[i].index = static_cast<uint32_t>(i);
  }
  const StopOnThrow stop_on_throw(runs);
  SessionContext ctx{seams, events, session.keep_on_memory_full};

  const auto endedByUser = [&]() -> std::optional<std::string> {
    auto ended = endedBeforeStart(seams.abandon, seams.stop);
    if (!ended) return std::nullopt;
    if (ended->by_stop) events.stoppedEmpty();
    return std::move(ended->text);
  };
  for (DeviceRun& run : runs) {
    auto asked = AskedDecoders::ask(run.dev->request, seams);
    if (!asked) return std::unexpected(named(run, asked.error()));
    run.decoders = std::move(*asked);
  }
  const auto refusedByDecoders = [&](const DeviceRun& run, std::string why) -> std::unexpected<std::string> {
    if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
    return std::unexpected(named(run, std::move(why)));
  };
  for (DeviceRun& run : runs) {
    const auto needs = run.decoders.waitChecked(seams);
    if (!needs) return refusedByDecoders(run, needs.error());
    run.needs = *needs;
  }
  for (DeviceRun& run : runs) {
    if (auto prepared = prepareDevice(run, seams); !prepared) return std::unexpected(named(run, prepared.error()));
  }
  for (const DeviceRun& run : runs) events.planned(run.index, *run.plan, run.trigger());
  const auto reserved = reserveMemory(runs, session, seams, named);
  if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
  if (!reserved) return std::unexpected(reserved.error());
  for (DeviceRun& run : runs) {
    for (const AcquireWarning& warning : run.warnings) events.warning(run.index, warning);
  }
  for (DeviceRun& run : runs) {
    const auto& values = run.dev->request.properties;
    if (values.empty()) continue;
    auto set = run.dev->transport.setProperties(run.id(), bitoscope::host::pipe::kLaAcquisitionFacetName, values);
    if (!set) {
      return std::unexpected(named(run, propertiesNotSet(run.id(), set.error())));
    }
    events.propertiesSet(run.index, run.id(), values);
  }
  for (DeviceRun& run : runs) {
    for (const auto& [facet, values] : run.dev->request.other_facet_properties) {
      if (values.empty()) continue;
      auto set = run.dev->transport.setProperties(run.id(), facet, values);
      if (!set) {
        return std::unexpected(named(run, propertiesNotSet(facet, set.error())));
      }
      events.propertiesSet(run.index, run.id(), values);
    }
  }
  for (DeviceRun& run : runs) {
    if (auto started = run.decoders.start(seams); !started) return refusedByDecoders(run, started.error());
  }
  if (auto ended = endedByUser()) return std::unexpected(std::move(*ended));
  for (DeviceRun& run : runs) {
    if (auto started = startAttempt(ctx, run); !started) return failSession(ctx, runs, named(run, started.error().message));
  }

  uint64_t attempt = 1;
  const uint64_t attempts_allowed = uint64_t{session.start_retries} + 1;
  std::string lost_starts;

  std::optional<uint32_t> memory_full;
  for (;;) {
    std::vector<DeviceRun*> ended;
    std::optional<uint64_t> now;
    for (DeviceRun& run : runs) {
      if (!run.running) continue;
      hearDriverEnd(run);
      if (memory_full) stopWithSession(run, runs[*memory_full], seams);
      if (run.capture->status() != CaptureStatus::Running) {
        ended.push_back(&run);
        continue;
      }
      if (events.wantsProgress()) {
        if (!now) now = seams.now_ms();
        if (!run.progress_given || *now - run.last_progress_ms >= seams.for_test.progress_interval_ms) {
          events.progress(run.index, *now, progressOf(*run.capture, *run.ring, run.trigger()));
          run.progress_given = true;
          run.last_progress_ms = *now;
        }
      }
    }

    const std::string where = attempt > 1 ? std::format(" (attempt {} of {})", attempt, attempts_allowed)
                                          : std::string();
    std::vector<LostStart> lost;
    for (DeviceRun* run : ended) {
      events.waitEnded(run->index);
      auto done = finishAttempt(ctx, *run);
      if (done) {
        run->result = std::move(*done);
        const auto& shortfall = run->result->shortfall;
        if (shortfall && shortfall->reason == bitoscope::capture::ShortReason::Memory && !memory_full) {
          memory_full = run->index;
        }
        continue;
      }
      AttemptError error = std::move(done.error());
      if (run->dev->capture_ended) {
        if (const auto said = run->dev->capture_ended(run->request.capture_id);
            said && said->reason != ipc::la::EndReason::sampleLimitReached && !said->message.empty() &&
            error.message.find(said->message) == std::string::npos) {
          const std::string cut_by_ring = said->message.substr(0, ::bitoscope::bulk_ring::kReasonBytes - 1);
          const size_t at = said->message.size() >= ::bitoscope::bulk_ring::kReasonBytes ? error.message.find(cut_by_ring)
                                                                            : std::string::npos;
          if (at != std::string::npos) {
            error.message.replace(at, cut_by_ring.size(), said->message);
          } else {
            error.message += std::format(" (driver reported: {})", said->message);
          }
        }
      }
      if (!error.isRetryable()) return failSession(ctx, runs, named(*run, error.message + where));
      std::string what = describeLostStart(error, seams.inactivity_timeout_ms);
      lost.push_back(LostStart{run, std::move(error), std::move(what)});
    }

    if (!lost.empty()) {
      const LostStart& first = lost.front();
      lost_starts += std::format("{}{}: ", attempt > 1 ? "; attempt " : "attempt ", attempt);
      for (size_t i = 0; i < lost.size(); ++i) {
        if (i > 0) lost_starts += ", and ";
        lost_starts += several ? std::format("device '{}': {}", lost[i].run->id(), lost[i].lost) : lost[i].lost;
      }
      if (attempt >= attempts_allowed) {
        if (attempts_allowed == 1) return failSession(ctx, runs, named(*first.run, first.error.message));
        return failSession(ctx, runs,
                           std::format("capture failed and nothing was saved - all {} attempts lost their start ({}); "
                                       "last: {}", attempts_allowed, lost_starts,
                                       named(*first.run, first.error.message)));
      }
      for (DeviceRun& run : runs) {
        if (run.running) {
          if (auto stopped = stopForRestart(ctx, run); !stopped) {
            return failSession(ctx, runs, named(run, stopped.error() + where));
          }
        } else if (run.result && !run.not_stopped) {
          if (auto reclaimed = reclaimForRestart(run); !reclaimed) {
            return failSession(ctx, runs, named(run, reclaimed.error() + where));
          }
        }
      }
      if (std::ranges::any_of(runs, [](const DeviceRun& run) { return run.not_stopped.has_value(); })) {
        return failSession(ctx, runs, std::format("capture failed and nothing was saved - {}", lost_starts));
      }
      const std::string last_lost = std::format(
          "{}{}", first.error.no_data ? "attempt received no data: " : "attempt lost its start: ", first.error.message);
      const std::string next = std::format("{} of {}", attempt + 1, attempts_allowed);
      if (seams.abandon.stop_requested()) {
        return failSession(ctx, runs,
                           named(*first.run, std::format("interrupted before attempt {}; nothing was saved - last {}",
                                                         next, last_lost)));
      }
      if (seams.stop.stop_requested()) {
        return failSession(ctx, runs,
                           named(*first.run, std::format("stopped by user before attempt {}; nothing was saved - last "
                                                         "{}", next, last_lost)));
      }
      std::vector<uint64_t> old_ids;
      for (DeviceRun& run : runs) {
        old_ids.push_back(run.request.capture_id);
        run.request.capture_id = seams.new_capture_id ? seams.new_capture_id() : uint64_t{0};
        if (run.request.capture_id == 0) {
          return failSession(ctx, runs, named(run, noCaptureIdMessage()));
        }
      }
      for (const LostStart& one : lost) {
        const DeviceRun& run = *one.run;
        events.retrying(run.index, AcquireRetry{one.lost, old_ids[run.index], run.request.capture_id, attempt + 1,
                                                attempts_allowed, run.id()});
      }
      ++attempt;
      memory_full.reset();
      for (DeviceRun& run : runs) {
        if (auto renewed = renewDecoders(run, seams); !renewed) return failSession(ctx, runs, named(run, renewed.error()));
      }
      for (DeviceRun& run : runs) {
        run.stopped_for.reset();
        if (auto started = startAttempt(ctx, run); !started) {
          return failSession(ctx, runs,
                             named(run, std::format("{} (attempt {} of {})", started.error().message, attempt,
                                                    attempts_allowed)));
        }
      }
    }

    bool any_running = false;
    for (const DeviceRun& run : runs) any_running = any_running || run.running;
    if (!any_running) break;
    if (ended.empty()) seams.sleep_ms(kPollMs);
  }
  if (seams.abandon.stop_requested()) {
    return failSession(ctx, runs, "interrupted while analyzer was being stopped; nothing was saved");
  }

  SessionResult result;
  for (DeviceRun& run : runs) {
    AcquireResult& kept = *run.result;
    if (memory_full && run.index != *memory_full && !kept.shortfall) {
      bitoscope::capture::Shortfall shortfall;
      shortfall.requested_samples = kept.requested_samples;
      shortfall.stored_samples = kept.summary.stored_samples;
      shortfall.requested_post_trigger_samples = kept.requested_post_trigger_samples;
      shortfall.stored_post_trigger_samples = kept.requested_post_trigger_samples;
      shortfall.reason = bitoscope::capture::ShortReason::StoppedWithSession;
      shortfall.memory_full_device = *memory_full;
      kept.shortfall = shortfall;
    }
    (void)kept.session->releaseUnusedMemory();
    if (run.not_stopped) {
      events.warning(run.index, AcquireWarning{AcquireWarning::Kind::NotStopped, keptAlthough(*run.not_stopped), std::nullopt});
    }
    events.completed(run.index, kept.summary, *run.plan, *kept.session, kept.shortfall);
    result.devices.push_back(std::move(kept));
  }
  return result;
}

std::expected<SessionResult, std::string> runSession(std::span<const SessionDevice> devices,
                                                     const SessionRequest& session, const AcquisitionSeams& seams,
                                                     AcquisitionEvents& events) {
  auto result = runSessionBody(devices, session, seams, events);
  bitoscope::heap::giveFreeHeapBack();
  return result;
}

}

}

std::expected<SessionResult, std::string> acquireSession(std::span<const SessionDevice> devices,
                                                         const SessionRequest& session, const AcquisitionSeams& seams,
                                                         AcquisitionEvents& events) {
  return detail::runSession(devices, session, seams, events);
}

std::expected<MemoryCheck, std::string> checkMemoryBeforeStart(const AcquireRequest& req, const SessionRequest& session,
                                                               const AcquisitionSeams& seams) {
  const auto decoders = leastNeedsOfDecoders(req, seams);
  if (!decoders) return std::unexpected(decoders.error());
  const auto planning = detail::planWithPackersThatFit(req, session, seams, *decoders);
  if (!planning) return std::unexpected(planning.error());
  const auto counted = countedReservation(*planning);
  if (!counted) return std::unexpected(counted.error());
  auto floor = detail::answerFromFloor(*counted, req.trigger, planning->decoders.historySamples,
                                       planning->taken_as_it_grows, seams.words);
  if (!floor) return std::unexpected(std::move(floor.error()));

  MemoryCheck check;
  const bitoscope::capture::MemoryBudget& budget = planning->shape.budget;
  check.promise = {budget.bytes, planning->pack_workers};
  check.needed_bytes = budget.reserve + budget.held_back + planning->shape.arena_target;
  if (*floor) {
    check.answer = MemoryCheck::Answer::Warn;
    check.floor_samples = (*floor)->floor_samples;
    check.text = std::move((*floor)->text);
  }
  return check;
}

std::expected<void, std::string> checkDecodersBeforeStart(const AcquireRequest& request, const AcquisitionSeams& seams) {
  auto asked = AskedDecoders::ask(request, seams);
  if (!asked) return std::unexpected(asked.error());
  if (auto checked = asked->waitChecked(seams); !checked) return std::unexpected(checked.error());
  return {};
}

std::expected<AcquireResult, std::string> acquire(const SessionDevice& device, const SessionRequest& session,
                                                  const AcquisitionSeams& seams, AcquisitionEvents& events) {
  auto result = acquireSession(std::span<const SessionDevice>(&device, 1), session, seams, events);
  if (!result) return std::unexpected(std::move(result.error()));
  return std::move(result->devices.front());
}

}
