/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_session.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

#include "numbers_as_text.h"

namespace bitoscope::capture {

namespace {

bool windowOutlastsTailRefresh(const CapturePlan& plan) {
  return uint64_t{plan.samplesPerWindow()} * 1'000'000 > kTailRefreshMs * plan.sampleRateMilliHz();
}

std::expected<host::WindowAssembler, std::string> makeAssembler(const CapturePlan& plan, uint32_t pack_workers) {
  const uint64_t num_buffers = windowPoolBuffers(pack_workers);
  if (num_buffers > std::numeric_limits<uint32_t>::max()) {
    return std::unexpected(std::format(
        "{} windows in flight to packers need {} window buffers, more than pool can hold",
        packPoolDepth(pack_workers), num_buffers));
  }
  host::AssemblerConfig config;
  config.samples_per_window = plan.samplesPerWindow();
  config.num_buffers = static_cast<uint32_t>(num_buffers);
  try {
    return host::WindowAssembler::create(config, plan.channels());
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format(
        "out of memory reserving {} window buffers of {} samples across {} channels for "
        "capture's {} samples",
        config.num_buffers, config.samples_per_window, plan.channels(), plan.totalSamples()));
  } catch (const std::length_error&) {
    return std::unexpected(std::format("cannot reserve {} window buffers: more memory than this platform can address",
                                       config.num_buffers));
  }
}

}

std::expected<std::unique_ptr<CaptureSession>, std::string> CaptureSession::create(RawCaptureBuffer&& buffer,
    SessionConfig config) {
  if (!config.now_ms) return std::unexpected("session needs clock");
  if (buffer.finalized()) return std::unexpected("capture buffer is already finalized");
  if (buffer.windowCount() != 0) return std::unexpected("capture buffer is not empty");

  std::optional<TriggerSearch> search;
  if (config.trigger) {
    auto made = TriggerSearch::create(*config.trigger,
                                      {config.device_channels, std::move(config.trigger_sources), config.trigger_lag_samples,
                                       config.trigger_kept_bytes_for_test},
                                      buffer.plan());
    if (!made) return std::unexpected(made.error());
    if (auto armed = buffer.armHistory(made->historySamples()); !armed) return std::unexpected(armed.error());
    search = std::move(*made);
  }
  auto assembler = makeAssembler(buffer.plan(), config.pack_workers);
  if (!assembler) return std::unexpected(assembler.error());

  std::unique_ptr<CaptureSession> session(
      new CaptureSession(std::move(buffer), std::move(*assembler), std::move(search), std::move(config)));
  if (auto reserved = session->reserveTail(); !reserved) return std::unexpected(reserved.error());
  if (auto started = session->startPackers(); !started) return std::unexpected(started.error());
  return session;
}

CaptureSession::CaptureSession(RawCaptureBuffer&& buffer, host::WindowAssembler&& assembler, std::optional<TriggerSearch> search,
    SessionConfig config)
    : config_(std::move(config)), search_(std::move(search)), assembler_(std::move(assembler)),
      on_window_([this](host::WindowLease lease) { onWindow(std::move(lease)); }), store_(std::move(buffer), storeConfig()) {
  if (!triggered()) kept_ = KeptRange{0, 0, this->buffer().plan().totalSamples(), std::nullopt};
  wait_limit_.abandon = &abandon_waits_;
  wait_limit_.now_ms = config_.now_ms;
  wait_limit_.timeout_ms = config_.inactivity_timeout_ms;
  wait_limit_.poll = std::chrono::milliseconds(config_.buffer_wait_poll_ms);
  assembler_.setWaitLimit(wait_limit_);
}

CaptureSession::~CaptureSession() {
  if (search_) search_->letSourcesGo();
}

WindowStoreConfig CaptureSession::storeConfig() {
  WindowStoreConfig store;
  store.block_supply = config_.block_supply;
  store.pre_trigger_samples = config_.trigger ? config_.trigger->pre_trigger_samples : 0;
  store.stop_asked = [this] { return stopAsked(); };
  store.committed = [this] { publishSnapshotLocked(); };
  store.alter_packed_for_test = config_.pack_hooks_for_test.alter_packed;
  store.before_history_summary_for_test = config_.before_history_summary_for_test;
  return store;
}

CaptureSession::Answer CaptureSession::reserveTail() {
  const CapturePlan& plan = buffer().plan();
  if (!config_.live_tail || !windowOutlastsTailRefresh(plan)) return {};
  if (auto reserved = published_.reserveTail(plan.channels(), plan.samplesPerWindow()); !reserved) return reserved;
  tail_enabled_ = true;
  return {};
}

CaptureSession::Answer CaptureSession::startPackers() {
  if (config_.pack_workers == 0) return {};
  PackPoolConfig packers;
  packers.workers = config_.pack_workers;
  packers.depth = config_.pack_depth_for_test;
  packers.hooks = config_.pack_hooks_for_test;
  return store_.startPackers(std::move(packers));
}

void CaptureSession::deviceStarted() {
  std::lock_guard lock(mutex_);
  const uint64_t now = config_.now_ms();
  last_activity_ms_ = now;
  if (search_) search_->begin(now);
}

CaptureSession::Answer CaptureSession::submit(const host::ChunkView& chunk) {
  std::lock_guard lock(mutex_);
  if (finished_) return std::unexpected("capture session is finished");
  if (config_.capture_id != 0 && chunk.capture_id != config_.capture_id) return passOver(chunk);
  ++chunks_received_;
  if (auto not_stored = storeFailureNotYetToldLocked()) return std::unexpected(std::move(*not_stored));
  if (failure_ || stream_end_ || reached_ || taking_ || stopAsked()) return {};
  if (auto refused = refuseUnlessNext(chunk)) return *std::move(refused);
  window_failure_.clear();
  const bool as_runs = chunk.encoding == host::SampleEncoding::ChannelRuns;
  if (auto not_taken = as_runs ? takeRuns(chunk) : takeUnpacked(chunk)) return *std::move(not_taken);
  return arrivedUpTo(chunk.first_sample_index + chunk.num_samples);
}

CaptureSession::Answer CaptureSession::passOver(const host::ChunkView& chunk) {
  if (chunk.capture_id == 0) {
    return fail(FailureKind::DriverIgnoresId, arrived_to_, 0, [this] {
      return std::format("driver '{}' sent chunk without capture id ({:#x}) that START "
                         "carried, so it does not echo it and its chunks cannot be told from "
                         "earlier capture's",
                         config_.driver_device_id, config_.capture_id);
    });
  }
  ++foreign_chunks_;
  return {};
}

std::optional<CaptureSession::Answer> CaptureSession::refuseUnlessNext(const host::ChunkView& chunk) {
  const uint64_t planned_rate = buffer().plan().sampleRateMilliHz();
  const uint64_t first = chunk.first_sample_index;
  if (chunk.sample_rate_milli_hz != planned_rate) {
    return fail(FailureKind::Rejected, first, 0, [&] {
      return std::format("chunk at sample {} rejected: chunk sample rate {} mHz differs from plan's {} mHz", first,
                         chunk.sample_rate_milli_hz, planned_rate);
    });
  }
  if (first < arrived_to_) {
    return fail(FailureKind::Rejected, first, 0, [&] {
      return std::format("chunk at sample {} rejected: next expected is {} - overlapping, duplicated or out of order", first,
                         display_text::withThousands(arrived_to_));
    });
  }
  if (first == arrived_to_) return std::nullopt;
  const uint64_t first_lost = arrived_to_;
  const uint64_t lost = first - first_lost;
  if (seen_chunk_) {
    return fail(FailureKind::Gap, first_lost, lost, [&] {
      return std::format("gap: samples {} to {} ({} samples) never arrived; next chunk begins at sample {}", first_lost,
                         first - 1, lost, first);
    });
  }
  return fail(FailureKind::StartUpLoss, 0, lost, [&] {
    return std::format("start-up loss: first chunk begins at sample {}, so samples 0 to {} ({} samples) were lost", first,
                       lost - 1, lost);
  });
}

std::optional<CaptureSession::Answer> CaptureSession::takeUnpacked(const host::ChunkView& chunk) {
  if (arrives_as_runs_ == true) {
    return reject(chunk, "unpacked chunk cannot join capture that began with channel-runs chunks", chunk.first_sample_index);
  }
  arrives_as_runs_ = false;
  taking_ = true;
  const auto accepted = assembler_.submit(chunk, on_window_);
  taking_ = false;
  if (accepted) return std::nullopt;
  const auto wait_ended = assembler_.waitEnded();
  if (!wait_ended) return reject(chunk, accepted.error(), chunk.first_sample_index);
  if (*wait_ended == host::WaitEnd::TimedOut && !failure_) return recordStall(arrived_to_, accepted.error());
  return std::unexpected(failure_ ? failure_->message : accepted.error());
}

std::optional<CaptureSession::Answer> CaptureSession::takeRuns(const host::ChunkView& chunk) {
  if (arrives_as_runs_ == false) {
    return reject(chunk, "channel-runs chunk cannot join capture that began with unpacked chunks", chunk.first_sample_index);
  }
  arrives_as_runs_ = true;
  taking_ = true;
  const auto added = addRuns(chunk);
  taking_ = false;
  if (added) return std::nullopt;
  const uint64_t at = (std::max)(chunk.first_sample_index, runs_ ? runs_->windowStart() : 0);
  if (auto rejected = reject(chunk, added.error(), at); !rejected) return rejected;
  return std::nullopt;
}

CaptureSession::Answer CaptureSession::addRuns(const host::ChunkView& chunk) {
  const CapturePlan& plan = buffer().plan();
  if (chunk.num_channels != plan.channels()) {
    return std::unexpected(std::format("chunk has {} channels, capture has {}", chunk.num_channels, plan.channels()));
  }
  if (!runs_) {
    auto made = RunIntake::create(plan);
    if (!made) return std::unexpected(made.error());
    if (auto reserved = store_.reserveForRuns(); !reserved) return reserved;
    runs_ = std::move(*made);
  }
  return runs_->add(chunk, config_.now_ms(), [this](const RunWindow& window) { return onRunWindow(window); });
}

CaptureSession::Answer CaptureSession::arrivedUpTo(uint64_t end) {
  seen_chunk_ = true;
  last_activity_ms_ = config_.now_ms();
  arrived_to_ = end;
  if (kept_ && arrived_to_ >= kept_->end) reachEndLocked();
  if (!window_failure_.empty()) return std::unexpected(std::exchange(window_failure_, std::string{}));
  if (auto not_stored = storeFailureNotYetToldLocked()) return std::unexpected(std::move(*not_stored));
  refreshTailLocked();
  return {};
}

void CaptureSession::onWindow(host::WindowLease lease) {
  if (triggered() && (failure_ || waitsAbandoned())) return;
  if (!kept_) {
    const auto found = search_->scan(lease);
    if (!found) return failTrigger(found.error());
    store(lease);
    return settleOnHit(*found);
  }
  host::WindowInfo& info = lease.info();
  info.first_sample_index -= kept_->store_origin;
  const uint64_t end = kept_->endInStore();
  if (info.first_sample_index >= end) return;
  const uint64_t room = end - info.first_sample_index;
  if (info.num_samples > room) info.num_samples = static_cast<uint32_t>(room);
  store(lease);
}

CaptureSession::Answer CaptureSession::onRunWindow(const RunWindow& window) {
  if (triggered() && (failure_ || waitsAbandoned())) return {};
  if (!kept_) return searchRunWindow(window);
  const uint64_t origin = kept_->store_origin;
  if (window.first_sample < origin) {
    return std::unexpected(std::format("window at sample {} begins before kept range at sample {}", window.first_sample, origin));
  }
  const uint64_t end = kept_->endInStore();
  RunWindow in_store = window;
  in_store.first_sample -= origin;
  if (in_store.first_sample >= end) return {};
  const uint64_t room = end - in_store.first_sample;
  if (window.num_samples > room) in_store.kept_samples = static_cast<uint32_t>(room);
  store(in_store);
  return {};
}

CaptureSession::Answer CaptureSession::searchRunWindow(const RunWindow& window) {
  std::optional<uint64_t> hit;
  {
    const auto lines = search_->linesOf(window);
    if (!lines) return std::unexpected(lines.error());
    const auto found = search_->scan(*lines);
    if (!found) {
      failTrigger(found.error());
      return {};
    }
    hit = *found;
  }
  store(window);
  settleOnHit(hit);
  return {};
}

void CaptureSession::store(host::WindowLease& lease) {
  const uint64_t first = lease.info().first_sample_index;
  afterStoring(first, store_.store(lease, wait_limit_));
}

void CaptureSession::store(const RunWindow& window) {
  afterStoring(window.first_sample, store_.store(window, runs_->packing(), wait_limit_));
}

void CaptureSession::afterStoring(uint64_t first_in_store, const WindowStore::Waited& stored) {
  if (store_.storesAtOnce()) return adoptStoreFailureLocked();
  if (stored || stored.error() != host::WaitEnd::TimedOut) return;
  const uint64_t first = first_in_store + storeOrigin();
  (void)recordStall(first, std::format("no pack slot was freed within {} ms: window at "
                                       "sample {} could not be handed to packers",
                                       config_.inactivity_timeout_ms, first));
}

void CaptureSession::flushTailLocked() {
  if (taking_) return;
  taking_ = true;
  assembler_.flush(on_window_);
  flushRunsLocked();
  taking_ = false;
}

void CaptureSession::flushRunsLocked() {
  if (!runs_) return;
  auto flushed = runs_->flush([this](const RunWindow& window) { return onRunWindow(window); });
  if (flushed) return;
  const uint64_t at = runs_->windowStart();
  if (stopAsked() || keptEndsBeforeLocked(at)) return;
  const uint64_t lost = (std::min)(arrived_to_, endOfKeptLocked().value_or(arrived_to_)) - at;
  failInWindow({FailureKind::StoreError, at, lost, windowNotStoredText(at, lost, flushed.error())});
}

void CaptureSession::reachEndLocked() {
  flushTailLocked();
  if (taking_) return;
  reached_ = true;
}

void CaptureSession::requestStop() {
  stop_requested_.store(true, std::memory_order_release);
  abandonWaits();
}

void CaptureSession::requestKeepStop() {
  keep_stop_requested_.store(true, std::memory_order_release);
  if (config_.block_supply) config_.block_supply->abandon();
}

void CaptureSession::abandonWaits() {
  abandon_waits_.store(true, std::memory_order_release);
  assembler_.wakeWaiters();
  store_.wakeWaiters();
}

void CaptureSession::failSource(uint64_t at_sample, uint64_t lost_samples, std::string_view reason) {
  std::lock_guard lock(mutex_);
  (void)fail(FailureKind::Dropped, at_sample, lost_samples, [&] {
    const std::string lost =
        lost_samples == 0
            ? std::format("delivered nothing from sample {} on", at_sample)
            : std::format("lost samples {} to {} ({} samples) and delivered nothing after them",
                          at_sample, at_sample + lost_samples - 1, lost_samples);
    return std::format("driver '{}' {}: {}", config_.driver_device_id, lost, reason);
  });
}

void CaptureSession::sourceEnded() {
  std::lock_guard lock(mutex_);
  if (finished_ || observeLocked() != CaptureStatus::Running) return;
  (void)fail(FailureKind::EndedEarly, arrived_to_, missingLocked(), [this] { return endedEarlyTextLocked(); });
}

void CaptureSession::sourceInvalid(std::string_view reason) {
  std::lock_guard lock(mutex_);
  (void)fail(FailureKind::Rejected, arrived_to_, 0, [&] {
    return std::format("bulk ring from driver '{}' is not valid: {}", config_.driver_device_id, reason);
  });
}

void CaptureSession::takingFailed(const std::exception_ptr& thrown, KeptSamples kept) noexcept {
  const bool in_doubt = kept == KeptSamples::InDoubt;
  std::lock_guard lock(mutex_);
  const bool memory_may_yet_fill = !in_doubt && !store_.allCommitted() && !searching();
  adoptStoreFailureLocked();
  if (finished_ || failure_) return;
  const bool ended_before = stream_end_ || reached_ || stopAsked() || store_.memoryFull();
  if (ended_before && !in_doubt) return;
  std::optional<CaptureFailure>& ended = memory_may_yet_fill ? stream_end_ : failure_;
  ended = CaptureFailure{in_doubt ? FailureKind::Dropped : FailureKind::StoreError, arrived_to_, 0, std::string()};
  explain(*ended, [&] {
    if (in_doubt) {
      return std::format("driver '{}' failed, and what it lost could not be read: {}", config_.driver_device_id,
                         describeThrown(thrown, "reading it"));
    }
    return std::format("samples from sample {} on could not be taken: {}", arrived_to_, describeThrown(thrown, "taking them"));
  });
}

uint64_t CaptureSession::missingLocked() const {
  const std::optional<uint64_t> end = endOfKeptLocked();
  return end && *end > arrived_to_ ? *end - arrived_to_ : 0;
}

std::string CaptureSession::endedEarlyTextLocked() const {
  const std::string arrived = std::format("{} samples in {} chunk(s)", arrived_to_, chunks_received_);
  const std::optional<uint64_t> end = endOfKeptLocked();
  if (!end) {
    const std::optional<std::string>& unanswered = search_->unanswered();
    return std::format("stream ended early: driver '{}' ended it after {}, while "
                       "trigger was still waiting to fire{}",
                       config_.driver_device_id, arrived, unanswered ? std::format(" ({})", *unanswered) : std::string());
  }
  return std::format("stream ended early: driver '{}' ended it after {}, but capture "
                     "runs to sample {}; samples {} to {} ({} samples) never arrived",
                     config_.driver_device_id, arrived, *end - 1, arrived_to_, *end - 1, missingLocked());
}

void CaptureSession::settleOnHit(std::optional<uint64_t> hit) {
  if (!hit) return;
  const bool hit_before_time_was_over = scanned_to_at_timeout_ && *hit < *scanned_to_at_timeout_;
  if (hit_before_time_was_over && !end_told_) {
    latched_.reset();
    scanned_to_at_timeout_.reset();
  }
  search_->fire();
  keepAround(*hit);
}

void CaptureSession::keepAround(uint64_t trigger) {
  if (const auto drained = store_.drain(wait_limit_); !drained) {
    if (drained.error() == host::WaitEnd::TimedOut) {
      (void)recordStall(trigger, std::format("packers did not commit pre-trigger "
                                             "history within {} ms of trigger at sample {}",
                                             config_.inactivity_timeout_ms, trigger));
    }
    return;
  }
  adoptStoreFailureLocked();
  if (failure_) return;

  const AskedAroundTrigger asked{config_.trigger->pre_trigger_samples, config_.trigger->post_trigger_samples};
  if (auto reaches = checkHistoryReaches(trigger, asked, store_.liveHistory()); !reaches) {
    return failInWindow(std::move(reaches.error()));
  }
  const uint64_t begin = trigger - asked.before;
  const auto origin = store_.settleHistory(begin, trigger + asked.after);
  if (!origin) {
    return failInWindow({FailureKind::TriggerShortfall, begin, 0,
                         std::format("pre-trigger history for trigger at sample {} could not be "
                                     "settled: {}",
                                     trigger, origin.error())});
  }
  auto kept = keptAroundTrigger(trigger, asked, *origin, buffer().plan());
  if (!kept) return failInWindow(std::move(kept.error()));
  {
    auto commits = store_.lockCommits();
    kept_ = *kept;
    publishSnapshotLocked();
  }
  store_.summarizeHistory();
}

void CaptureSession::hearTriggerLocked() {
  adoptStoreFailureLocked();
  if (!searching() || !search_->hasSources() || end_told_ || failure_ || stop_requested_) return;
  const auto heard = search_->hearSources();
  if (!heard) return sourceFailedLocked(heard.error());
  settleOnHit(*heard);
  const bool everything_kept_had_arrived = kept_ && arrived_to_ >= kept_->end;
  if (!everything_kept_had_arrived) return;
  reachEndLocked();
  if (stream_end_ && keptEndsBeforeLocked(stream_end_->sample_index)) stream_end_.reset();
  if (latched_ == CaptureStatus::TimedOut) latched_.reset();
}

void CaptureSession::sourceFailedLocked(const trigger_row::Problem& problem) {
  const bool last_word_not_needed = search_->askedForLastWord() && search_->knownTo() >= answerNeededUpToLocked();
  if (last_word_not_needed) return search_->letSourcesGo();
  if (stopAsked()) {
    search_->leaveUnanswered(trigger_row::problemText(problem));
    return search_->letSourcesGo();
  }
  if (!stream_end_) return failTrigger(problem);
  search_->leaveUnanswered(trigger_row::problemText(problem));
  judgeStreamEndLocked();
}

void CaptureSession::failTrigger(const trigger_row::Problem& problem) {
  const uint64_t sample = search_->knownTo();
  failInWindow({FailureKind::Trigger, sample, 0,
                std::format("trigger cannot go on at sample {}: {}", display_text::withThousands(sample),
                            trigger_row::problemText(problem))});
}

uint64_t CaptureSession::answerNeededUpToLocked() const { return scanned_to_at_timeout_.value_or(search_->scannedTo()); }

bool CaptureSession::awaitsTriggerLocked() {
  if (!searching() || failure_ || finished_ || stop_requested_) return false;
  return search_->awaitsAnswerUpTo(answerNeededUpToLocked(), config_.now_ms());
}

bool CaptureSession::awaitsEndOfDecodersLocked() const {
  if (!searching() || failure_ || stream_end_ || finished_ || stop_requested_) return false;
  return search_->awaitsEndOfSources(config_.now_ms());
}

template <typename Text>
CaptureSession::Answer CaptureSession::fail(FailureKind kind, uint64_t sample_index, uint64_t lost, const Text& text) {
  const bool all_stored_before_outcome_is_read = store_.allCommitted();
  adoptStoreFailureLocked();
  const bool touches_nothing_kept = keptEndsBeforeLocked(sample_index);
  if (finished_ || failure_ || touches_nothing_kept) return {};
  CaptureFailure loss{kind, sample_index, lost, std::string()};
  explain(loss, text);
  std::optional<CaptureFailure>& told =
      awaitsTriggerLocked() || !all_stored_before_outcome_is_read ? stream_end_ : failure_;
  if (told && told->sample_index <= sample_index) return std::unexpected(std::move(loss.message));
  told = std::move(loss);
  return std::unexpected(told->message);
}

CaptureSession::Answer CaptureSession::reject(const host::ChunkView& chunk, std::string_view why, uint64_t at) {
  return fail(FailureKind::Rejected, at, 0,
              [&] { return std::format("chunk at sample {} rejected: {}", chunk.first_sample_index, why); });
}

void CaptureSession::failInWindow(CaptureFailure failure) {
  if (window_failure_.empty()) window_failure_ = failure.message;
  if (!failure_) failure_ = std::move(failure);
}

std::unexpected<std::string> CaptureSession::recordStall(uint64_t sample, const std::string& what) {
  abandonWaits();
  failInWindow({FailureKind::Stalled, sample, 0, std::format("internal stall: {}; nothing more can be stored", what)});
  return std::unexpected(failure_->message);
}

void CaptureSession::adoptStoreFailureLocked() {
  std::optional<CaptureFailure> of_store = store_.takeFailure();
  if (of_store && !failure_) failure_ = std::move(of_store);
  if (failure_) nameFailure(*failure_);
}

std::string CaptureSession::storeFailureTextLocked() const {
  if (!store_.failureText().empty()) return std::string(store_.failureText());
  if (failure_ && failure_->kind == store_.failureKind()) return failure_->message;
  return "window could not be stored, so nothing from it on is";
}

std::optional<std::string> CaptureSession::storeFailureNotYetToldLocked() {
  if (!store_.failed()) return std::nullopt;
  adoptStoreFailureLocked();
  if (std::exchange(store_failure_told_, true)) return std::nullopt;
  auto commits = store_.lockCommits();
  return storeFailureTextLocked();
}

bool CaptureSession::memoryFullBeforeLocked(uint64_t sample) const {
  const std::optional<uint64_t> stored = store_.storedWhenMemoryFilled();
  return stored && (taking_ || storeOrigin() + *stored <= sample);
}

std::optional<uint64_t> CaptureSession::endOfKeptLocked() const {
  return kept_ ? std::optional<uint64_t>(kept_->end) : std::nullopt;
}

bool CaptureSession::keptEndsBeforeLocked(uint64_t sample) const {
  if (kept_ && kept_->end <= sample) return true;
  if (reached_) return false;
  return (stopAsked() && arrived_to_ <= sample) || memoryFullBeforeLocked(sample);
}

void CaptureSession::judgeStreamEndLocked() {
  if (!stream_end_) return;
  const bool ended_keeping_nothing = latched_ == CaptureStatus::TimedOut || latched_ == CaptureStatus::Interrupted;
  if (!failure_ && !ended_keeping_nothing && !memoryFullBeforeLocked(stream_end_->sample_index)) {
    failure_ = std::move(*stream_end_);
    if (failure_->kind == FailureKind::EndedEarly) {
      failure_->lost_samples = missingLocked();
      explain(*failure_, [this] { return endedEarlyTextLocked(); });
    }
  }
  stream_end_.reset();
}

CaptureStatus CaptureSession::status() {
  std::lock_guard lock(mutex_);
  hearTriggerLocked();
  if (observeLocked() == CaptureStatus::Running) return CaptureStatus::Running;
  if (store_.allCommitted()) judgeStreamEndLocked();
  if (search_) search_->letSourcesGo();
  return statusLocked();
}

CaptureStatus CaptureSession::statusLocked() {
  if (finished_) return end_;
  const bool all_stored_before_outcome_is_read = (reached_ || stream_end_) && store_.allCommitted();
  adoptStoreFailureLocked();
  const bool full_before_stop_is_read = store_.memoryFull();
  StatusFacts facts;
  facts.data_failed = failure_.has_value();
  facts.stream_ended = stream_end_.has_value();
  facts.memory_full_before_stream_end = stream_end_ && memoryFullBeforeLocked(stream_end_->sample_index);
  facts.every_window_stored = all_stored_before_outcome_is_read;
  facts.abandon_asked = stop_requested_;
  facts.stop_asked = keep_stop_requested_.load(std::memory_order_acquire);
  facts.end_noticed_before = latched_;
  facts.memory_full = full_before_stop_is_read;
  facts.every_sample_arrived = reached_;
  facts.session_stop_asked = session_stop_requested_.load(std::memory_order_acquire);
  const bool time_may_decide = !facts.data_failed && !facts.abandon_asked && !facts.stop_asked && !facts.end_noticed_before;
  if (time_may_decide) {
    const uint64_t now = config_.now_ms();
    facts.trigger_time_over = search_ && search_->timeIsOver(now);
    facts.silent_too_long = last_activity_ms_ && now - *last_activity_ms_ >= config_.inactivity_timeout_ms;
  }
  return statusOf(facts);
}

CaptureStatus CaptureSession::observeLocked() {
  const CaptureStatus now = statusLocked();
  if (now == CaptureStatus::Running) return now;
  if (now != CaptureStatus::Failed && !latched_ && !finished_) latchLocked(now);
  end_told_ = end_told_ || !(awaitsTriggerLocked() || awaitsEndOfDecodersLocked());
  if (end_told_) return now;
  search_->askForLastWord(config_.now_ms());
  return CaptureStatus::Running;
}

void CaptureSession::latchLocked(CaptureStatus end) {
  latched_ = end;
  timed_out_before_first_chunk_ = end == CaptureStatus::TimedOut && !seen_chunk_;
  const bool time_was_over = end == CaptureStatus::Interrupted && !stop_requested_ && search_ &&
                             search_->timeIsOver(config_.now_ms());
  if (time_was_over) scanned_to_at_timeout_ = search_->scannedTo();
}

std::expected<CaptureSummary, std::string> CaptureSession::finish() {
  std::lock_guard lock(mutex_);
  if (finished_) return finish_result_;
  hearTriggerLocked();
  if (search_) search_->letSourcesGo();
  if (!reached_ && !searching() && !stream_end_) flushTailLocked();
  drainStoreLocked();
  judgeStreamEndLocked();
  {
    auto commits = store_.lockCommits();
    publishSnapshotLocked();
    if (auto done = store_.finalize(); !done) return std::unexpected(done.error());
    arena_used_bytes_.store(buffer().arenaUsedBytes(), std::memory_order_relaxed);
  }
  end_ = statusLocked();
  if (end_ == CaptureStatus::Running) end_ = CaptureStatus::Interrupted;
  if (!latched_) timed_out_before_first_chunk_ = end_ == CaptureStatus::TimedOut && !seen_chunk_;
  finished_ = true;
  store_.releasePackers();
  assembler_.releaseWindows();
  if (store_.failed() && store_.failureKind() == FailureKind::StoreError) {
    finish_result_ = std::unexpected(storeFailureTextLocked());
  } else {
    finish_result_ = summaryLocked();
  }
  return finish_result_;
}

void CaptureSession::drainStoreLocked() {
  const auto drained = store_.drain(wait_limit_);
  if (drained) return;
  if (drained.error() == host::WaitEnd::TimedOut) {
    (void)recordStall(arrived_to_, std::format("packers did not commit windows in flight within "
                                               "{} ms of end of capture",
                                               config_.inactivity_timeout_ms));
  }
  store_.dropWindowsInFlight();
}

CaptureSummary CaptureSession::summaryLocked() const {
  CaptureSummary summary;
  summary.end = end_;
  summary.requested_samples = requestedSamples();
  summary.stored_samples = captureExtentLocked().count;
  summary.not_stored_samples = store_.samplesNotStored();
  summary.shortfall_samples = summary.requested_samples > summary.stored_samples
                                  ? summary.requested_samples - summary.stored_samples
                                  : 0;
  summary.capture_id = config_.capture_id;
  summary.foreign_chunks = foreign_chunks_;
  return summary;
}

std::expected<uint64_t, std::string> CaptureSession::releaseUnusedMemory() {
  std::lock_guard lock(mutex_);
  if (!finished_) return std::unexpected("capture session is not finished");
  return store_.releaseUnusedBlocks();
}

std::expected<Reservation, std::string> CaptureSession::releaseReservation() {
  std::lock_guard lock(mutex_);
  if (!finished_) return std::unexpected("capture session is not finished");
  return store_.releaseReservation();
}

uint64_t CaptureSession::requestedSamples() const {
  if (!config_.trigger) return buffer().plan().totalSamples();
  return config_.trigger->pre_trigger_samples + config_.trigger->post_trigger_samples;
}

CaptureProgress CaptureSession::progress() const {
  std::lock_guard lock(mutex_);
  CaptureProgress p;
  p.requested_samples = requestedSamples();
  p.arrived_samples = kept_ ? (std::min)(arrived_to_ - kept_->begin, p.requested_samples) : 0;
  p.stored_samples = published_.read().extent.count;
  p.memory_used_bytes = arena_used_bytes_.load(std::memory_order_relaxed);
  p.memory_bytes = buffer().arenaBytes();
  if (search_) p.counts = search_->counts();
  p.armed = searching();
  if (p.armed) {
    p.armed_ms = search_->searchedMs(config_.now_ms());
    p.history_complete = arrived_to_ >= config_.trigger->pre_trigger_samples;
  }
  return p;
}

std::optional<CaptureFailure> CaptureSession::failure() const {
  std::lock_guard lock(mutex_);
  std::optional<CaptureFailure> told = failure_ ? failure_ : store_.failureNotTaken();
  if (told) nameFailure(*told);
  return told;
}

bool CaptureSession::timedOutBeforeFirstChunk() {
  std::lock_guard lock(mutex_);
  return observeLocked() == CaptureStatus::TimedOut && timed_out_before_first_chunk_;
}

bool CaptureSession::triggerTimedOut() const {
  std::lock_guard lock(mutex_);
  if (stop_requested_) return false;
  if (latched_) return scanned_to_at_timeout_.has_value();
  return search_ && search_->timeIsOver(config_.now_ms());
}

uint64_t CaptureSession::chunksReceived() const {
  std::lock_guard lock(mutex_);
  return chunks_received_;
}

uint64_t CaptureSession::foreignChunks() const {
  std::lock_guard lock(mutex_);
  return foreign_chunks_;
}

std::optional<uint64_t> CaptureSession::triggerOrigin() const {
  std::lock_guard lock(mutex_);
  return triggerOriginLocked();
}

std::optional<uint64_t> CaptureSession::triggerSampleIndex() const {
  std::lock_guard lock(mutex_);
  return triggerSampleLocked();
}

std::vector<uint64_t> CaptureSession::triggerReached() const {
  std::lock_guard lock(mutex_);
  if (!search_) return {};
  return {search_->reached().begin(), search_->reached().end()};
}

std::optional<std::string> CaptureSession::triggerUnanswered() const {
  std::lock_guard lock(mutex_);
  return search_ ? search_->unanswered() : std::nullopt;
}

std::optional<std::string> CaptureSession::triggerToldAfterEnd() const {
  std::lock_guard lock(mutex_);
  return search_ ? search_->toldAfterEnd() : std::nullopt;
}

bool CaptureSession::triggerSourcesUsed() const {
  std::lock_guard lock(mutex_);
  return search_ && search_->usedSources();
}

void CaptureSession::letTriggerSourcesGo() {
  std::lock_guard lock(mutex_);
  if (search_) search_->letSourcesGo();
}

CaptureExtent CaptureSession::captureExtent() const {
  std::lock_guard lock(mutex_);
  auto commits = store_.lockCommits();
  return captureExtentLocked();
}

CaptureExtent CaptureSession::captureExtentLocked() const {
  return kept_ ? kept_->extentOf(buffer().storedSamples()) : CaptureExtent{};
}

std::optional<uint64_t> CaptureSession::triggerSampleLocked() const { return kept_ ? kept_->trigger : std::nullopt; }

std::optional<uint64_t> CaptureSession::triggerOriginLocked() const {
  return triggerSampleLocked() ? std::optional<uint64_t>(kept_->begin) : std::nullopt;
}

void CaptureSession::publishSnapshotLocked() {
  published_.publish(captureExtentLocked(), triggerOriginLocked(), triggerSampleLocked());
  arena_used_bytes_.store(buffer().arenaUsedBytes(), std::memory_order_relaxed);
  if (config_.memory) config_.memory->holdsBuffers(store_.bytesBesideBlocks() + assembler_.usedBufferBytes());
}

void CaptureSession::refreshTailLocked() {
  if (!tail_enabled_) return;
  if (tail_refreshed_ms_ && *last_activity_ms_ - *tail_refreshed_ms_ < kTailRefreshMs) return;
  if (!kept_ || !store_.allCommitted()) return;
  auto commits = store_.lockCommits();
  const CaptureExtent extent = captureExtentLocked();
  const uint64_t filling_first = assembler_.fillingFirstSample() - kept_->store_origin;
  if (filling_first != extent.first_sample + extent.count) return;
  if (published_.publishTail(extent, triggerOriginLocked(), triggerSampleLocked(), assembler_.fillingWindow(),
                             assembler_.filledSamples())) {
    tail_refreshed_ms_ = last_activity_ms_;
  }
}

}
