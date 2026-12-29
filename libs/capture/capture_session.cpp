/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_session.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <limits>
#include <new>
#include <stdexcept>
#include <system_error>

#include "crc32c.h"
#include "display_text.h"
#include "numbers_as_text.h"
#include "ring_encoding.h"
#include "run_segment.h"
#include "triggered_window.h"

namespace bitoscope::capture {

std::expected<std::unique_ptr<CaptureSession>, std::string> CaptureSession::create(RawCaptureBuffer&& buffer,
    SessionConfig config) {
  if (!config.now_ms) return std::unexpected("session needs clock");
  if (buffer.finalized()) return std::unexpected("capture buffer is already finalized");
  if (buffer.windowCount() != 0) return std::unexpected("capture buffer is not empty");

  const CapturePlan& plan = buffer.plan();
  std::optional<trigger_row::RowEngine> trigger;
  const uint64_t num_buffers = windowPoolBuffers(config.pack_workers);

  if (config.trigger) {
    const bitoscope::trigger::TriggerRequest& spec = *config.trigger;
    if (config.device_channels.size() != plan.channels()) {
      return std::unexpected(std::format("trigger needs numbers of {} captured channels, not {}", plan.channels(),
                                         config.device_channels.size()));
    }
    if (auto usable = checkTriggeredWindow(plan.samplesPerWindow()); !usable) return std::unexpected(usable.error());
    const uint64_t window = plan.samplesPerWindow();
    const uint64_t lag = config.trigger_lag_samples;
    const uint64_t oldest = oldestHitSamples(lag, static_cast<uint32_t>(window));
    const auto minimum = triggeredPlanSamples(spec.pre_trigger_samples, spec.post_trigger_samples, oldest, window);
    if (!minimum) {
      return std::unexpected(std::format(
          "trigger asks for {} samples before and {} after and may come {} samples late, which with one-window ({} "
          "samples) front-offset margin overflows 64-bit total",
          spec.pre_trigger_samples, spec.post_trigger_samples, oldest, window));
    }
    if (plan.totalSamples() < *minimum) {
      return std::unexpected(std::format(
          "capture plan holds {} samples, but trigger asking for {} ({} before "
          "trigger and {} after, known up to {} samples late) needs at least {}: plan must reserve one whole window of "
          "{} samples beyond pre + post as margin, because store keeps whole windows and "
          "so starts up to window before T - pre, and without room last "
          "post-trigger samples that were asked for would not fit",
          plan.totalSamples(), spec.pre_trigger_samples + spec.post_trigger_samples, spec.pre_trigger_samples,
          spec.post_trigger_samples, oldest, *minimum, window));
    }

    auto bound = trigger_row::bind(spec.row, config.device_channels, plan.sampleRateMilliHz(), spec.vocabularies);
    if (!bound) return std::unexpected(trigger_row::problemText(bound.error()));
    if (bound->sources.size() != config.trigger_sources.size()) {
      return std::unexpected(std::format("trigger waits for {} decoders, but capture was given {}",
                                         bound->sources.size(), config.trigger_sources.size()));
    }
    const size_t kept =
        config.trigger_kept_bytes_for_test.value_or(trigger_row::mostKeptBytes(*bound, lag + window));
    auto made = trigger_row::RowEngine::create(std::move(*bound), kept, lag);
    if (!made) return std::unexpected(made.error());
    for (size_t i = 0; i < config.trigger_sources.size(); ++i) {
      const auto captured = [&](uint32_t place) { return place < plan.channels(); };
      const auto& source = config.trigger_sources[i];
      if (source == nullptr || !std::ranges::all_of(source->places(), captured)) {
        return std::unexpected(std::format("decoder {} of trigger reads lines that are not captured", i + 1));
      }
    }
    trigger = std::move(*made);
    trigger->armFrom(spec.pre_trigger_samples);

    const uint64_t until_window_of_hit_ends = window;
    if (auto armed = buffer.armHistory(spec.pre_trigger_samples + oldest + until_window_of_hit_ends); !armed) {
      return std::unexpected(armed.error());
    }
  }
  if (num_buffers > std::numeric_limits<uint32_t>::max()) {
    return std::unexpected(std::format(
        "{} windows in flight to packers need {} window buffers, more than pool can hold",
        packPoolDepth(config.pack_workers), num_buffers));
  }

  bitoscope::host::AssemblerConfig assembler_config;
  assembler_config.samples_per_window = plan.samplesPerWindow();
  assembler_config.num_buffers = static_cast<uint32_t>(num_buffers);
  auto assembler = [&]() -> std::expected<bitoscope::host::WindowAssembler, std::string> {
    try {
      return bitoscope::host::WindowAssembler::create(assembler_config, plan.channels());
    } catch (const std::bad_alloc&) {
      return std::unexpected(std::format(
          "out of memory reserving {} window buffers of {} samples across {} channels for "
          "capture's {} samples",
          assembler_config.num_buffers, assembler_config.samples_per_window, plan.channels(),
          plan.totalSamples()));
    } catch (const std::length_error&) {
      return std::unexpected(std::format(
          "cannot reserve {} window buffers: more memory than this platform can address",
          assembler_config.num_buffers));
    }
  }();
  if (!assembler) return std::unexpected(assembler.error());

  const uint32_t pack_workers = config.pack_workers;
  PackPoolHooks hooks = config.pack_hooks_for_test;
  std::unique_ptr<CaptureSession> session(new CaptureSession(
      std::move(buffer), std::move(*assembler), std::move(config), std::move(trigger)));
  if (session->config_.live_tail && windowOutlastsTailRefresh(session->buffer_.plan())) {
    const CapturePlan& own = session->buffer_.plan();
    if (auto reserved = session->published_.reserveTail(own.channels(), own.samplesPerWindow()); !reserved) {
      return std::unexpected(reserved.error());
    }
    session->tail_enabled_ = true;
  }
  if (pack_workers != 0) {
    PackPoolConfig pool_config;
    pool_config.workers = pack_workers;
    pool_config.depth = session->config_.pack_depth_for_test;
    pool_config.hooks = std::move(hooks);
    CaptureSession* self = session.get();
    auto pool = PackPool::create(
        session->buffer_, std::move(pool_config),
        [self](const bitoscope::host::WindowInfo& info,
               const std::expected<PackedWindow, std::string>& packed) {
          self->commitPacked(info, packed);
        });
    if (!pool) return std::unexpected(pool.error());
    session->pack_pool_ = std::move(*pool);
  }
  return session;
}

CaptureSession::~CaptureSession() {
  endHistoryPass();
  if (config_.block_supply) config_.block_supply->abandon();
  letSourcesGoLocked();
  if (pack_pool_) pack_pool_->abandon();
}

std::expected<void, std::string> CaptureSession::submit(const bitoscope::host::ChunkView& chunk) {
  std::lock_guard lock(mutex_);
  if (finished_) return std::unexpected("capture session is finished");
  if (config_.capture_id != 0 && chunk.capture_id != config_.capture_id) {
    if (chunk.capture_id == 0) {
      return fail(FailureKind::DriverIgnoresId, next_expected_, 0, [this] {
        return std::format("driver '{}' sent chunk without capture id ({:#x}) that START "
                           "carried, so it does not echo it and its chunks cannot be told from "
                           "earlier capture's",
                           config_.driver_device_id, config_.capture_id);
      });
    }
    ++foreign_chunks_;
    return {};
  }
  ++chunks_received_;
  if (auto store_error = takeCommitErrorLocked()) return std::unexpected(std::move(*store_error));
  if (failure_ || stream_end_ || reached_ || taking_) return {};
  if (keep_stop_requested_.load(std::memory_order_acquire)) return {};
  if (session_stop_requested_.load(std::memory_order_acquire)) return {};

  const CapturePlan& plan = buffer_.plan();
  if (chunk.sample_rate_milli_hz != plan.sampleRateMilliHz()) {
    return fail(FailureKind::Rejected, chunk.first_sample_index, 0, [&] {
      return std::format("chunk at sample {} rejected: chunk sample rate {} mHz differs from plan's {} mHz",
                         chunk.first_sample_index, chunk.sample_rate_milli_hz, plan.sampleRateMilliHz());
    });
  }

  if (chunk.first_sample_index > next_expected_) {
    const uint64_t first_lost = next_expected_;
    const uint64_t lost = chunk.first_sample_index - next_expected_;
    if (seen_chunk_) {
      return fail(FailureKind::Gap, first_lost, lost, [&] {
        return std::format("gap: samples {} to {} ({} samples) never arrived; next chunk begins at sample {}",
                           first_lost, first_lost + lost - 1, lost, chunk.first_sample_index);
      });
    }
    return fail(FailureKind::StartUpLoss, 0, lost, [&] {
      return std::format("start-up loss: first chunk begins at sample {}, so samples 0 to {} ({} samples) were lost",
                         chunk.first_sample_index, lost - 1, lost);
    });
  }
  if (chunk.first_sample_index < next_expected_) {
    return fail(FailureKind::Rejected, chunk.first_sample_index, 0, [&] {
      return std::format("chunk at sample {} rejected: next expected is {} - overlapping, duplicated or out of order",
                         chunk.first_sample_index, display_text::withThousands(next_expected_));
    });
  }

  window_failure_.clear();
  if (chunk.encoding == bitoscope::host::SampleEncoding::ChannelRuns) {
    if (canonical_seen_) {
      return reject(chunk, "channel-runs chunk cannot join capture that began with unpacked chunks",
                    chunk.first_sample_index);
    }
    runs_seen_ = true;
    taking_ = true;
    const auto taken = submitRuns(chunk);
    taking_ = false;
    if (!taken) {
      const uint64_t at = (std::max)(chunk.first_sample_index, run_assembler_ ? run_assembler_->windowStart() : 0);
      if (auto kept = reject(chunk, taken.error(), at); !kept) return kept;
    }
  } else {
    if (runs_seen_) {
      return reject(chunk, "unpacked chunk cannot join capture that began with channel-runs chunks",
                    chunk.first_sample_index);
    }
    canonical_seen_ = true;
    taking_ = true;
    const auto accepted = assembler_.submit(chunk, on_window_);
    taking_ = false;
    if (!accepted) {
      if (const auto ended = assembler_.waitEnded()) {
        if (*ended == bitoscope::host::WaitEnd::TimedOut && !failure_) {
          return recordStall(next_expected_, accepted.error());
        }
        return std::unexpected(failure_ ? failure_->message : accepted.error());
      }
      return reject(chunk, accepted.error(), chunk.first_sample_index);
    }
  }

  seen_chunk_ = true;
  last_activity_ms_ = config_.now_ms();
  const uint64_t end = chunk.first_sample_index + chunk.num_samples;
  next_expected_ = end;
  if (end > covered_) covered_ = end;
  const bool reached_end = triggered()
                               ? (absolute_end_.has_value() && covered_ >= *absolute_end_)
                               : covered_ >= plan.totalSamples();
  if (reached_end) reachEndLocked();
  if (!window_failure_.empty()) {
    return std::unexpected(std::exchange(window_failure_, std::string{}));
  }
  if (auto store_error = takeCommitErrorLocked()) return std::unexpected(std::move(*store_error));
  refreshTailLocked();
  return {};
}

void CaptureSession::flushTailLocked() {
  if (taking_) return;
  taking_ = true;
  assembler_.flush(on_window_);
  flushRunsLocked();
  taking_ = false;
}

void CaptureSession::reachEndLocked() {
  flushTailLocked();
  if (taking_) return;
  reached_ = true;
}

void CaptureSession::failSource(uint64_t at_sample, uint64_t lost_samples,
    std::string_view reason) {
  std::lock_guard lock(mutex_);
  adoptCommitFailureLocked();
  (void)fail(FailureKind::Dropped, at_sample, lost_samples, [&] {
    const std::string lost =
        lost_samples == 0
            ? std::format("delivered nothing from sample {} on", at_sample)
            : std::format("lost samples {} to {} ({} samples) and delivered nothing after them",
                          at_sample, at_sample + lost_samples - 1, lost_samples);
    return std::format("driver '{}' {}: {}", config_.driver_device_id, lost, display_text::displayText(reason));
  });
}

void CaptureSession::sourceEnded() {
  std::lock_guard lock(mutex_);
  adoptCommitFailureLocked();
  if (finished_ || observeLocked() != CaptureStatus::Running) return;
  (void)fail(FailureKind::EndedEarly, next_expected_, missingLocked(), [this] { return endedEarlyTextLocked(); });
}

uint64_t CaptureSession::missingLocked() const {
  const std::optional<uint64_t> end = endOfKeptLocked();
  return end && *end > next_expected_ ? *end - next_expected_ : 0;
}

std::string CaptureSession::endedEarlyTextLocked() const {
  const uint64_t got = next_expected_;
  const std::string arrived = std::format("{} samples in {} chunk(s)", got, chunks_received_);
  const std::optional<uint64_t> end = endOfKeptLocked();
  if (!end) {
    return std::format("stream ended early: driver '{}' ended it after {}, while "
                       "trigger was still waiting to fire{}",
                       config_.driver_device_id, arrived,
                       trigger_unanswered_ ? std::format(" ({})", *trigger_unanswered_) : std::string());
  }
  return std::format("stream ended early: driver '{}' ended it after {}, but capture "
                     "runs to sample {}; samples {} to {} ({} samples) never arrived",
                     config_.driver_device_id, arrived, *end - 1, got, *end - 1, missingLocked());
}

void CaptureSession::sourceInvalid(std::string_view reason) {
  std::lock_guard lock(mutex_);
  adoptCommitFailureLocked();
  (void)fail(FailureKind::Rejected, next_expected_, 0, [&] {
    return std::format("bulk ring from driver '{}' is not valid: {}", config_.driver_device_id, reason);
  });
}

void CaptureSession::takingFailed(const std::exception_ptr& thrown, KeptSamples kept) noexcept {
  const bool in_doubt = kept == KeptSamples::InDoubt;
  std::lock_guard lock(mutex_);
  const bool memory_may_yet_fill = !in_doubt && !allCommitted() && (!triggered() || trigger_fired_);
  adoptCommitFailureLocked();
  if (finished_ || failure_) return;
  const bool ended_before = stream_end_ || reached_ || keepingStopAsked() || buffer_.overflowSamples() != 0;
  if (ended_before && !in_doubt) return;
  std::optional<CaptureFailure>& ended = memory_may_yet_fill ? stream_end_ : failure_;
  ended = CaptureFailure{in_doubt ? FailureKind::Dropped : FailureKind::StoreError, next_expected_, 0, std::string()};
  explain(*ended, [&] {
    if (in_doubt) {
      return std::format("driver '{}' failed, and what it lost could not be read: {}", config_.driver_device_id,
                         describeThrown(thrown, "reading it"));
    }
    return std::format("samples from sample {} on could not be taken: {}", next_expected_,
                       describeThrown(thrown, "taking them"));
  });
}

std::expected<CaptureSummary, std::string> CaptureSession::finish() {
  std::lock_guard lock(mutex_);
  if (finished_) return finish_result_;
  hearTriggerLocked();
  letSourcesGoLocked();
  {
    const bool armed_unfired = triggered() && !trigger_fired_;
    if (!reached_ && !armed_unfired && !stream_end_) flushTailLocked();
    if (pack_pool_) {
      if (auto drained = pack_pool_->drain(wait_limit_); !drained) {
        if (drained.error() == bitoscope::host::WaitEnd::TimedOut) {
          (void)recordStall(next_expected_,
                            std::format("packers did not commit windows in flight within "
                                        "{} ms of end of capture",
                                        config_.inactivity_timeout_ms));
        }
        pack_pool_->abandon();
      }
    }
    judgeStreamEndLocked();
    {
      auto commits = commitLockAfterSessionLock();
      publishSnapshotLocked();
      auto done = buffer_.finalize();
      if (!done) return std::unexpected(done.error());
      arena_used_bytes_.store(buffer_.arenaUsedBytes(), std::memory_order_relaxed);
      if (config_.block_supply) config_.block_supply->close();
    }
    end_ = statusLocked();
    if (end_ == CaptureStatus::Running) end_ = CaptureStatus::Interrupted;
    if (!latched_) {
      timed_out_before_first_chunk_ = end_ == CaptureStatus::TimedOut && !seen_chunk_;
    }
    finished_ = true;
    if (pack_pool_) pack_pool_->release();
    assembler_.releaseWindows();
  }
  auto commits = commitLockAfterSessionLock();
  if (commitFailed() && commit_failure_kind_ == FailureKind::StoreError) {
    finish_result_ = std::unexpected(commitErrorText());
    return finish_result_;
  }
  CaptureSummary summary;
  summary.end = end_;
  summary.requested_samples =
      config_.trigger ? config_.trigger->pre_trigger_samples +
                            config_.trigger->post_trigger_samples
                      : buffer_.plan().totalSamples();
  summary.stored_samples = captureExtentLocked().count;
  summary.not_stored_samples = buffer_.overflowSamples() + skipped_samples_;
  summary.shortfall_samples = summary.requested_samples > summary.stored_samples
                                  ? summary.requested_samples - summary.stored_samples
                                  : 0;
  summary.capture_id = config_.capture_id;
  summary.foreign_chunks = foreign_chunks_;
  finish_result_ = summary;
  return finish_result_;
}

CaptureProgress CaptureSession::progress() const {
  std::lock_guard lock(mutex_);
  CaptureProgress p;
  p.requested_samples = config_.trigger ? config_.trigger->pre_trigger_samples +
                                              config_.trigger->post_trigger_samples
                                        : buffer_.plan().totalSamples();
  const uint64_t first = triggered() ? trigger_origin_.value_or(covered_) : 0;
  p.arrived_samples = (std::min)(covered_ - first, p.requested_samples);
  p.stored_samples = published_.read().extent.count;
  p.memory_used_bytes = arena_used_bytes_.load(std::memory_order_relaxed);
  p.memory_bytes = buffer_.arenaBytes();
  if (trigger_) p.counts = trigger_row::stepCounts(trigger_->reached());
  p.armed = triggered() && !trigger_fired_;
  if (p.armed) {
    const uint64_t now = config_.now_ms();
    p.armed_ms = armed_at_ms_ && now > *armed_at_ms_ ? now - *armed_at_ms_ : 0;
    p.history_complete = covered_ >= config_.trigger->pre_trigger_samples;
  }
  return p;
}

CaptureSession::CaptureSession(RawCaptureBuffer&& buffer,
    bitoscope::host::WindowAssembler&& assembler, SessionConfig config,
    std::optional<trigger_row::RowEngine> trigger) : buffer_(std::move(buffer)), assembler_(std::move(assembler)), config_(std::move(config)), trigger_(std::move(trigger)), trigger_lines_(trigger_ ? trigger_->lines().size() : 0) {
  if (trigger_) {
    trigger_places_.assign(trigger_->lines().begin(), trigger_->lines().end());
    sources_ = std::move(config_.trigger_sources);
    source_news_.resize(sources_.size());
    for (const auto& source : sources_) {
      source_lines_.emplace_back(source->places().size());
      for (const uint32_t place : source->places()) {
        if (!std::ranges::contains(trigger_places_, place)) trigger_places_.push_back(place);
      }
    }
  }
  wait_limit_.abandon = &abandon_waits_;
  wait_limit_.now_ms = config_.now_ms;
  wait_limit_.timeout_ms = config_.inactivity_timeout_ms;
  wait_limit_.poll = std::chrono::milliseconds(config_.buffer_wait_poll_ms);
  assembler_.setWaitLimit(wait_limit_);
  on_window_ = [this](bitoscope::host::WindowLease lease) {
    if (triggered()) {
      onTriggeredWindow(std::move(lease));
    } else {
      clipAndAppend(lease, buffer_.plan().totalSamples());
    }
  };
}

std::expected<void, std::string> CaptureSession::submitRuns(const bitoscope::host::ChunkView& chunk) {
  const CapturePlan& plan = buffer_.plan();
  if (chunk.num_channels != plan.channels()) {
    return std::unexpected(std::format("chunk has {} channels, capture has {}", chunk.num_channels, plan.channels()));
  }
  if (!run_assembler_) {
    auto made = RunWindowAssembler::create(plan.channels(), plan.samplesPerWindow());
    if (!made) return std::unexpected(made.error());
    if (pack_pool_) {
      if (auto reserved = pack_pool_->reserveForRuns(); !reserved) return reserved;
    }
    run_assembler_.emplace(std::move(*made));
    stream_lag_.emplace(plan.sampleRateMilliHz());
  }
  constexpr uint64_t kTooFarBehindMs = 100;
  const uint64_t behind_ms = stream_lag_->behindMs(config_.now_ms(), chunk.first_sample_index + chunk.num_samples);
  run_packing_ = behind_ms > kTooFarBehindMs ? RunPacking::AsTheyCame : RunPacking::AsPulses;
  try {
    run_segments_.resize(plan.channels());
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory for {} channel segments", plan.channels()));
  }
  if (auto split = bitoscope::plugin_ring::splitChannelRuns(chunk.payload, chunk.num_channels, run_segments_);
      !split) {
    return std::unexpected(split.error());
  }
  return run_assembler_->add(chunk.first_sample_index, chunk.num_samples, run_segments_,
                             [this](const RunWindow& window) { return appendRunWindow(window); });
}

std::expected<void, std::string> CaptureSession::appendRunWindow(const RunWindow& window) {
  if (!triggered()) return storeRunWindow(window, 0, buffer_.plan().totalSamples());
  if (failure_ || abandon_waits_.load(std::memory_order_acquire)) return {};
  if (store_origin_) return storeRunWindow(window, *store_origin_, store_end_);
  return armRunWindow(window);
}

std::expected<void, std::string> CaptureSession::storeRunWindow(const RunWindow& window, uint64_t origin,
    uint64_t end) {
  if (window.first_sample < origin) {
    return std::unexpected(std::format("window at sample {} begins before kept range at sample {}",
                                       window.first_sample, origin));
  }
  const uint64_t first = window.first_sample - origin;
  if (first >= end) return {};
  RunWindow kept = window;
  kept.first_sample = first;
  if (window.num_samples > end - first) kept.kept_samples = static_cast<uint32_t>(end - first);
  store(kept);
  return {};
}

std::expected<bitoscope::host::WindowLease, std::string> CaptureSession::triggerChannelsOf(const RunWindow& window) {
  const CapturePlan& plan = buffer_.plan();
  if (!trigger_scan_pool_) {
    try {
      trigger_scan_pool_ = std::make_unique<bitoscope::host::WindowPool>(
          1, plan.channels(), static_cast<uint32_t>(plan.samplesPerWindow()));
    } catch (const std::bad_alloc&) {
      return std::unexpected(
          std::format("no memory to look for trigger in window at sample {}", window.first_sample));
    }
  }
  std::optional<bitoscope::host::WindowLease> lease = trigger_scan_pool_->acquire();
  if (!lease) return std::unexpected("buffer for looking for trigger is still in use");
  const size_t bytes = (static_cast<size_t>(window.num_samples) + 7) / 8;
  for (const uint32_t line : trigger_places_) {
    const RunChannel& channel = window.channels[line];
    const std::span<uint8_t> raw = lease->channel(line).first(bytes);
    if (channel.codec == SegmentCodec::Runs) {
      if (auto decoded = decodeRunSegment(channel.bytes, raw); !decoded) return std::unexpected(decoded.error());
    } else if (channel.bytes.size() == bytes) {
      std::copy(channel.bytes.begin(), channel.bytes.end(), raw.begin());
    } else {
      return std::unexpected(std::format("channel {} of window at sample {} holds {} bytes, not {}", line,
                                         window.first_sample, channel.bytes.size(), bytes));
    }
  }
  bitoscope::host::WindowInfo& info = lease->info();
  info.first_sample_index = window.first_sample;
  info.sample_rate_milli_hz = plan.sampleRateMilliHz();
  info.num_channels = plan.channels();
  info.num_samples = window.num_samples;
  return std::move(*lease);
}

std::expected<void, std::string> CaptureSession::armRunWindow(const RunWindow& window) {
  {
    auto lease = triggerChannelsOf(window);
    if (!lease) return std::unexpected(lease.error());
    if (const auto scanned = scanForTrigger(*lease); !scanned) {
      failTrigger(scanned.error());
      return {};
    }
  }
  store(window);
  settleOnNews();
  return {};
}

void CaptureSession::flushRunsLocked() {
  if (!run_assembler_) return;
  auto flushed = run_assembler_->flush([this](const RunWindow& window) { return appendRunWindow(window); });
  if (flushed) return;
  const uint64_t at = run_assembler_->windowStart();
  if (keepingStopAsked() || keptEndsBeforeLocked(at)) return;
  const uint64_t lost = (std::min)(next_expected_, endOfKeptLocked().value_or(next_expected_)) - at;
  failInWindow(FailureKind::StoreError, at, lost,
               commitFailureText(FailureKind::StoreError, at, lost, flushed.error()));
}

void CaptureSession::clipAndAppend(bitoscope::host::WindowLease& lease, uint64_t end) {
  bitoscope::host::WindowInfo& info = lease.info();
  if (info.first_sample_index >= end) return;
  const uint64_t room = end - info.first_sample_index;
  if (info.num_samples > room) info.num_samples = static_cast<uint32_t>(room);
  store(lease);
}

template <typename Dispatch>
void CaptureSession::handToPackers(uint64_t first_sample, const Dispatch& dispatch) {
  if (abandon_waits_.load(std::memory_order_acquire)) return;
  const uint64_t first = first_sample + store_origin_.value_or(0);
  const auto dispatched = dispatch();
  if (dispatched || dispatched.error() != bitoscope::host::WaitEnd::TimedOut) return;
  (void)recordStall(first, std::format("no pack slot was freed within {} ms: window at "
                                       "sample {} could not be handed to packers",
                                       config_.inactivity_timeout_ms, first));
}

void CaptureSession::store(bitoscope::host::WindowLease& lease) {
  const bitoscope::host::WindowInfo info = lease.info();
  if (pack_pool_) {
    return handToPackers(info.first_sample_index, [&] { return pack_pool_->dispatch(std::move(lease), wait_limit_); });
  }
  commitInline(info, [&] { return buffer_.packForAppend(lease); });
}

void CaptureSession::store(const RunWindow& window) {
  if (pack_pool_) {
    return handToPackers(window.first_sample, [&] { return pack_pool_->dispatch(window, run_packing_, wait_limit_); });
  }
  bitoscope::host::WindowInfo info;
  info.first_sample_index = window.first_sample;
  info.num_samples = window.kept_samples;
  commitInline(info, [&] { return buffer_.packForAppend(window, run_packing_); });
}

template <typename Pack>
void CaptureSession::commitInline(const bitoscope::host::WindowInfo& info, const Pack& pack) {
  const uint64_t seq = inline_seq_++;
  commitWindow(info, [&] {
    auto packed = pack();
    if (config_.pack_hooks_for_test.alter_packed) config_.pack_hooks_for_test.alter_packed(seq, packed);
    return packed;
  });
  adoptCommitFailureLocked();
}

void CaptureSession::commitPacked(const bitoscope::host::WindowInfo& info,
    const std::expected<PackedWindow, std::string>& packed) {
  commitWindow(info, [&packed]() -> const auto& { return packed; });
}

template <typename Pack>
void CaptureSession::commitWindow(const bitoscope::host::WindowInfo& info, const Pack& pack) {
  const bool would_leave_gap = buffer_.overflowSamples() != 0;
  if (would_leave_gap || cut_by_stop_) {
    skipped_samples_ += info.num_samples;
    return;
  }
  if (commitFailed()) return;
  bool packed_whole = false;
  try {
    const std::expected<PackedWindow, std::string>& packed = pack();
    packed_whole = packed.has_value();
    if (packed_whole) {
      recordOutcome(info, buffer_.storeMode() == StoreMode::Armed
                              ? buffer_.appendArmed(*packed)
                              : buffer_.appendPacked(*packed, config_.block_supply.get()));
    } else {
      recordPackingFailure(info, packed.error());
    }
  } catch (...) {
    const std::string why = describeThrown(std::current_exception(), packed_whole ? "storing it" : "packing it");
    if (packed_whole) {
      recordCommitFailure(FailureKind::StoreError, info, why);
    } else {
      recordPackingFailure(info, why);
    }
  }
  publishSnapshotLocked();
}

void CaptureSession::recordOutcome(const bitoscope::host::WindowInfo& info,
    const std::expected<AppendOutcome, std::string>& stored) {
  if (!stored) {
    recordCommitFailure(FailureKind::StoreError, info, stored.error());
  } else if (*stored == AppendOutcome::NoRoomWhileArmed) {
    recordCommitFailure(FailureKind::TriggerShortfall, info, {});
  } else if (*stored == AppendOutcome::Stopped) {
    cut_by_stop_ = true;
  }
}

void CaptureSession::recordPackingFailure(const bitoscope::host::WindowInfo& info, std::string_view why) {
  if (!keepingStopAsked()) return recordCommitFailure(FailureKind::StoreError, info, why);
  cut_by_stop_ = true;
  skipped_samples_ += info.num_samples;
}

void CaptureSession::recordCommitFailure(FailureKind kind, const bitoscope::host::WindowInfo& info,
    std::string_view why) {
  commit_failed_.store(true, std::memory_order_release);
  commit_failure_kind_ = kind;
  const uint64_t first = info.first_sample_index + commit_origin_;
  try {
    commit_failure_ = CaptureFailure{kind, first, info.num_samples,
                                     commitFailureText(kind, first, info.num_samples, why)};
    commit_error_ = commit_failure_->message;
  } catch (...) {
    if (!commit_failure_) commit_failure_.emplace();
    commit_failure_->kind = kind;
    commit_failure_->sample_index = first;
    commit_failure_->lost_samples = info.num_samples;
  }
}

std::string CaptureSession::commitFailureText(FailureKind kind, uint64_t sample, uint64_t samples,
    std::string_view why) const {
  if (kind == FailureKind::TriggerShortfall) {
    return std::format(
        "memory for capture cannot hold pre-trigger history: window at sample "
        "{} ({} samples) found no room in it while trigger was awaited, so {} samples "
        "before trigger cannot be kept whatever data; nothing is saved - use shorter "
        "pre-trigger, lower rate, fewer channels, or larger memory budget",
        sample, samples, config_.trigger ? config_.trigger->pre_trigger_samples : 0);
  }
  return std::format(
      "window at sample {} ({} samples) could not be stored, so nothing from it on is: {}",
      sample, samples, why.empty() ? std::string_view("no memory was left to say why") : why);
}

void CaptureSession::adoptCommitFailureLocked() const {
  if (commitFailed()) {
    auto commits = commitLockAfterSessionLock();
    if (commit_failure_ && !failure_) failure_ = std::move(*commit_failure_);
    commit_failure_.reset();
  }
  if (failure_) nameFailure(*failure_);
}

template <typename Text>
void CaptureSession::explain(CaptureFailure& failure, const Text& text) noexcept {
  try {
    failure.message = text();
  } catch (...) {
  }
}

void CaptureSession::nameFailure(CaptureFailure& failure) noexcept {
  if (!failure.message.empty()) return;
  explain(failure, [&failure] {
    const uint64_t at = failure.sample_index;
    const uint64_t samples = failure.lost_samples;
    switch (failure.kind) {
      case FailureKind::TriggerShortfall:
        return std::format("memory for capture cannot hold pre-trigger history: window at sample {} ({} samples) "
                           "found no room in it", at, samples);
      case FailureKind::StoreError:
        if (samples == 0) return std::format("samples from sample {} on could not be taken", at);
        return std::format("window at sample {} ({} samples) could not be stored, so nothing from it on is", at, samples);
      case FailureKind::StartUpLoss:
      case FailureKind::Gap:
      case FailureKind::Dropped:
      case FailureKind::EndedEarly:
        if (samples == 0) return std::format("nothing arrived from sample {} on", at);
        return std::format("samples {} to {} ({} samples) never arrived", at, at + samples - 1, samples);
      case FailureKind::Rejected:
        return std::format("chunk at sample {} was refused", at);
      case FailureKind::DriverIgnoresId:
      case FailureKind::Trigger:
      case FailureKind::Stalled:
        break;
    }
    return std::format("capture could not go on at sample {}", at);
  });
}

std::optional<std::string> CaptureSession::takeCommitErrorLocked() {
  if (!commitFailed()) return std::nullopt;
  adoptCommitFailureLocked();
  auto commits = commitLockAfterSessionLock();
  if (commit_error_reported_) return std::nullopt;
  commit_error_reported_ = true;
  return commitErrorText();
}

void CaptureSession::onTriggeredWindow(bitoscope::host::WindowLease lease) {
  if (failure_ || abandon_waits_.load(std::memory_order_acquire)) return;

  if (store_origin_) {
    lease.info().first_sample_index -= *store_origin_;
    clipAndAppend(lease, store_end_);
    return;
  }

  if (const auto scanned = scanForTrigger(lease); !scanned) return failTrigger(scanned.error());

  store(lease);
  settleOnNews();
}

std::expected<void, trigger_row::Problem> CaptureSession::scanForTrigger(const bitoscope::host::WindowLease& window) {
  if (sources_used_ && sources_.empty()) return {};
  const uint64_t first = window.info().first_sample_index;
  const uint64_t samples = window.info().num_samples;
  const std::span<const uint32_t> lines = trigger_->lines();
  for (size_t i = 0; i < lines.size(); ++i) trigger_lines_[i] = window.channel(lines[i]);
  if (!sources_.empty()) giveToSources(window);
  const auto scanned = trigger_->scan(trigger_lines_, first, samples, takeFromSources());
  trigger_scanned_to_ = first + samples;
  if (!scanned) return std::unexpected(scanned.error());
  trigger_hit_ = *scanned;
  return {};
}

void CaptureSession::giveToSources(const bitoscope::host::WindowLease& window) {
  sources_used_ = true;
  for (size_t i = 0; i < sources_.size(); ++i) {
    const std::span<const uint32_t> places = sources_[i]->places();
    for (size_t l = 0; l < places.size(); ++l) source_lines_[i][l] = window.channel(places[l]);
    sources_[i]->give(source_lines_[i], window.info().first_sample_index, window.info().num_samples);
  }
}

std::span<const trigger_items::SourceNews> CaptureSession::takeFromSources() {
  for (size_t i = 0; i < sources_.size(); ++i) {
    source_news_[i] = sources_[i]->take();
    if (!trigger_told_after_end_) trigger_told_after_end_ = source_news_[i].toldAfterEnd;
  }
  return source_news_;
}

void CaptureSession::letSourcesGoLocked() {
  const bool next_attempt_may_use_them = !sources_used_;
  if (!next_attempt_may_use_them) {
    for (const auto& source : sources_) source->letGo();
  }
  sources_.clear();
  source_news_.clear();
}

bool CaptureSession::settleOnNews() {
  const auto hit = std::exchange(trigger_hit_, std::nullopt);
  if (!hit) return false;
  if (latched_timeout_ && !end_told_ && *hit < scanned_to_at_timeout_) {
    latched_.reset();
    latched_timeout_ = false;
  }
  trigger_fired_ = true;
  letSourcesGoLocked();
  settleOnHit(*hit);
  return true;
}

void CaptureSession::hearTriggerLocked() {
  if (sources_.empty() || trigger_fired_ || end_told_ || failure_ || stop_requested_) return;
  const auto heard = trigger_->hear(takeFromSources());
  if (!heard) return sourceFailedLocked(heard.error());
  trigger_hit_ = *heard;
  if (!settleOnNews() || !absolute_end_ || covered_ < *absolute_end_) return;
  reachEndLocked();
  if (stream_end_ && keptEndsBeforeLocked(stream_end_->sample_index)) stream_end_.reset();
  if (latched_ == CaptureStatus::TimedOut) latched_.reset();
}

void CaptureSession::sourceFailedLocked(const trigger_row::Problem& problem) {
  if (last_word_due_ms_ && triggerDecidedLocked()) {
    letSourcesGoLocked();
  } else if (keepingStopAsked()) {
    trigger_unanswered_ = trigger_row::problemText(problem);
    letSourcesGoLocked();
  } else if (stream_end_) {
    trigger_unanswered_ = trigger_row::problemText(problem);
    judgeStreamEndLocked();
  } else {
    failTrigger(problem);
  }
}

bool CaptureSession::triggerDecidedLocked() const {
  return trigger_->knownTo() >= (latched_timeout_ ? scanned_to_at_timeout_ : trigger_scanned_to_);
}

bool CaptureSession::awaitsTriggerLocked() const {
  if (!triggered() || trigger_fired_ || failure_ || finished_ || stop_requested_ || trigger_unanswered_) return false;
  const uint64_t now = config_.now_ms();
  if (triggerDecidedLocked()) return false;
  if (!last_word_due_ms_ || now < *last_word_due_ms_) return true;
  trigger_unanswered_ = std::format("decoder '{}' had not answered within {} ms", trigger_->slowestDecoder(), kTriggerLagMs);
  return false;
}

bool CaptureSession::awaitsEndOfDecodersLocked() const {
  if (!triggered() || trigger_fired_ || failure_ || stream_end_ || finished_ || stop_requested_) return false;
  if (!sources_used_ || sources_.empty() || trigger_unanswered_) return false;
  if (!last_word_due_ms_) return true;
  const auto over = [this](const trigger_items::SourceNews& news) { return news.knownTo > sources_ended_at_; };
  return config_.now_ms() < *last_word_due_ms_ && !std::ranges::all_of(source_news_, over);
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

void CaptureSession::failTrigger(const trigger_row::Problem& problem) {
  const uint64_t sample = trigger_->knownTo();
  failInWindow(FailureKind::Trigger, sample, 0,
               std::format("trigger cannot go on at sample {}: {}", display_text::withThousands(sample),
                           trigger_row::problemText(problem)));
}

void CaptureSession::settleOnHit(uint64_t trigger) {
  if (pack_pool_) {
    if (auto drained = pack_pool_->drain(wait_limit_); !drained) {
      if (drained.error() == bitoscope::host::WaitEnd::TimedOut) {
        (void)recordStall(trigger, std::format("packers did not commit pre-trigger "
                                               "history within {} ms of trigger at sample {}",
                                               config_.inactivity_timeout_ms, trigger));
      }
      return;
    }
  }
  adoptCommitFailureLocked();
  if (failure_) return;

  const uint64_t window = buffer_.plan().samplesPerWindow();
  const uint64_t pre = config_.trigger->pre_trigger_samples;
  const uint64_t post = config_.trigger->post_trigger_samples;

  LiveHistory live;
  {
    auto commits = commitLockAfterSessionLock();
    live = buffer_.liveHistory();
  }
  if (trigger < pre) {
    failInWindow(FailureKind::TriggerShortfall, trigger, pre - trigger,
                 std::format("trigger at sample {} asked for {} samples before it, but "
                             "stream began only {} samples before it",
                             trigger, pre, trigger));
    return;
  }
  const uint64_t begin = trigger - pre;
  if (live.windows == 0 || live.first_sample > begin) {
    const uint64_t held_from = live.windows == 0 ? trigger : live.first_sample;
    failInWindow(FailureKind::TriggerShortfall, begin, held_from - begin,
                 std::format("trigger at sample {} asked for {} samples back to sample "
                             "{} before it, but pre-trigger history holds only from sample "
                             "{}: {} samples of it are missing",
                             trigger, pre, begin, held_from, held_from - begin));
    return;
  }
  if (live.end_sample <= trigger) {
    failInWindow(FailureKind::TriggerShortfall, live.end_sample, trigger + 1 - live.end_sample,
                 std::format("trigger at sample {} is not in pre-trigger history, which "
                             "ends at sample {}",
                             trigger, live.end_sample));
    return;
  }

  std::expected<uint64_t, std::string> settled;
  {
    auto commits = commitLockAfterSessionLock();
    settled = buffer_.settleHistory(begin, trigger + post);
    if (settled) commit_origin_ = *settled;
  }
  if (!settled) {
    failInWindow(FailureKind::TriggerShortfall, begin, 0,
                 std::format("pre-trigger history for trigger at sample {} could not be "
                             "settled: {}",
                             trigger, settled.error()));
    return;
  }
  const uint64_t origin = *settled;

  if (origin % window != 0) {
    failInWindow(FailureKind::TriggerShortfall, origin, 0,
                 std::format("pre-trigger window begins at sample {}, which is not "
                             "whole window of {} samples from start of capture",
                             origin, window));
    return;
  }

  if (begin < origin || begin - origin >= window) {
    failInWindow(FailureKind::TriggerShortfall, origin, 0,
                 std::format("pre-trigger history kept for trigger at sample {} begins "
                             "at sample {}, which is not whole window of {} samples "
                             "holding sample {} (T - pre)",
                             trigger, origin, window, begin));
    return;
  }
  const uint64_t d = begin - origin;

  const uint64_t store_end = d + pre + post;
  const uint64_t plan_total = buffer_.plan().totalSamples();
  if (store_end > plan_total) {
    const uint64_t missing = store_end - plan_total;
    failInWindow(FailureKind::TriggerShortfall, origin + plan_total, missing,
                 std::format("capture would end at sample {}, but {} samples asked "
                             "for after trigger at sample {} run to sample {}: last "
                             "{} post-trigger samples would be missing",
                             origin + plan_total, post, trigger, trigger + post, missing));
    return;
  }

  {
    auto commits = commitLockAfterSessionLock();
    store_origin_ = origin;
    front_offset_ = d;
    store_end_ = store_end;
    absolute_end_ = trigger + post;
    trigger_origin_ = begin;
    trigger_sample_index_ = trigger;
    publishSnapshotLocked();
  }

  if (buffer_.hasPyramid()) {
    try {
      history_pass_ = std::thread([this] {
        if (config_.before_history_summary_for_test) config_.before_history_summary_for_test();
        (void)buffer_.summarizeHistory(history_stop_);
      });
    } catch (const std::system_error& e) {
      (void)buffer_.failHistorySummary(std::format("its thread could not start: {}", e.what()));
    }
  }
}

void CaptureSession::refreshTailLocked() {
  if (!tail_enabled_) return;
  if (tail_refreshed_ms_ && *last_activity_ms_ - *tail_refreshed_ms_ < kTailRefreshMs) return;
  if (triggered() && !store_origin_) return;
  if (!allCommitted()) return;
  auto commits = commitLockAfterSessionLock();
  const CaptureExtent extent = captureExtentLocked();
  const uint64_t extent_end = extent.first_sample + extent.count;
  const uint64_t filling_first = assembler_.fillingFirstSample() - store_origin_.value_or(0);
  if (filling_first != extent_end) return;
  if (published_.publishTail(extent, trigger_origin_, trigger_sample_index_, assembler_.fillingWindow(),
                             assembler_.filledSamples())) {
    tail_refreshed_ms_ = last_activity_ms_;
  }
}

CaptureExtent CaptureSession::captureExtentLocked() const {
  const uint64_t stored = buffer_.storedSamples();
  if (!triggered()) return CaptureExtent{0, stored};
  if (!store_origin_) return CaptureExtent{0, 0};
  const uint64_t held = stored > front_offset_ ? stored - front_offset_ : 0;
  const uint64_t requested =
      config_.trigger->pre_trigger_samples + config_.trigger->post_trigger_samples;
  return CaptureExtent{front_offset_, (std::min)(held, requested)};
}

void CaptureSession::failInWindow(FailureKind kind, uint64_t sample_index, uint64_t lost,
    std::string message) {
  if (!failure_) failure_ = CaptureFailure{kind, sample_index, lost, message};
  if (window_failure_.empty()) window_failure_ = std::move(message);
}

void CaptureSession::abandonWaits() {
  abandon_waits_.store(true, std::memory_order_release);
  history_stop_.store(true, std::memory_order_relaxed);
  assembler_.wakeWaiters();
  if (pack_pool_) pack_pool_->wakeWaiters();
  if (config_.block_supply) config_.block_supply->abandon();
}

std::unexpected<std::string> CaptureSession::recordStall(uint64_t sample,
    const std::string& what) {
  abandonWaits();
  failInWindow(FailureKind::Stalled, sample, 0,
               std::format("internal stall: {}; nothing more can be stored", what));
  return std::unexpected(failure_->message);
}

bool CaptureSession::memoryFullBeforeLocked(uint64_t sample) const {
  if (buffer_.overflowSamples() == 0) return false;
  auto commits = commitLockAfterSessionLock();
  return !cut_by_stop_ && (taking_ || store_origin_.value_or(0) + buffer_.storedSamples() <= sample);
}

std::optional<uint64_t> CaptureSession::endOfKeptLocked() const {
  if (triggered()) return absolute_end_;
  return buffer_.plan().totalSamples();
}

bool CaptureSession::keptEndsBeforeLocked(uint64_t sample) const {
  const std::optional<uint64_t> end = endOfKeptLocked();
  if (reached_ || (end && *end <= sample)) return *end <= sample;
  return (keepingStopAsked() && next_expected_ <= sample) || memoryFullBeforeLocked(sample);
}

template <typename Text>
std::expected<void, std::string> CaptureSession::fail(FailureKind kind, uint64_t sample_index, uint64_t lost,
    const Text& text) {
  const bool all_stored_before_outcome_is_read = allCommitted();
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

std::expected<void, std::string> CaptureSession::reject(const bitoscope::host::ChunkView& chunk,
    std::string_view why, uint64_t at) {
  return fail(FailureKind::Rejected, at, 0,
              [&] { return std::format("chunk at sample {} rejected: {}", chunk.first_sample_index, why); });
}

CaptureStatus CaptureSession::status() {
  std::lock_guard lock(mutex_);
  hearTriggerLocked();
  if (observeLocked() == CaptureStatus::Running) return CaptureStatus::Running;
  if (allCommitted()) judgeStreamEndLocked();
  letSourcesGoLocked();
  return statusLocked();
}

CaptureStatus CaptureSession::statusLocked() const {
  if (finished_) return end_;
  const bool all_stored_before_outcome_is_read = (reached_ || stream_end_) && allCommitted();
  adoptCommitFailureLocked();
  if (failure_) return CaptureStatus::Failed;
  if (stream_end_ && !latched_) {
    if (!all_stored_before_outcome_is_read) return CaptureStatus::Running;
    if (!memoryFullBeforeLocked(stream_end_->sample_index)) return CaptureStatus::Failed;
  }
  const bool full_before_stop_is_read = buffer_.overflowSamples() != 0;
  if (stop_requested_) return CaptureStatus::Interrupted;
  if (keep_stop_requested_.load(std::memory_order_acquire)) return CaptureStatus::Stopped;
  if (latched_) return *latched_;
  if (triggerTimedOutLocked()) return CaptureStatus::Interrupted;
  if (full_before_stop_is_read) return CaptureStatus::Full;
  if (reached_) {
    if (!all_stored_before_outcome_is_read) return CaptureStatus::Running;
    return session_stop_requested_.load(std::memory_order_acquire) ? CaptureStatus::Stopped : CaptureStatus::Complete;
  }
  if (last_activity_ms_ && config_.now_ms() - *last_activity_ms_ >= config_.inactivity_timeout_ms) {
    return CaptureStatus::TimedOut;
  }
  if (session_stop_requested_.load(std::memory_order_acquire)) return CaptureStatus::Stopped;
  return CaptureStatus::Running;
}

CaptureStatus CaptureSession::observeLocked() const {
  const CaptureStatus now = statusLocked();
  if (!latched_ && now != CaptureStatus::Running && now != CaptureStatus::Failed &&
      !finished_) {
    latched_ = now;
    latched_timeout_ = now == CaptureStatus::Interrupted && !stop_requested_ &&
                       triggerTimedOutLocked();
    timed_out_before_first_chunk_ = now == CaptureStatus::TimedOut && !seen_chunk_;
    if (latched_timeout_) scanned_to_at_timeout_ = trigger_scanned_to_;
  }
  if (now == CaptureStatus::Running) return now;
  end_told_ = end_told_ || !(awaitsTriggerLocked() || awaitsEndOfDecodersLocked());
  if (end_told_) return now;
  if (!last_word_due_ms_) {
    last_word_due_ms_ = config_.now_ms() + kTriggerLagMs;
    sources_ended_at_ = trigger_scanned_to_;
    for (const auto& source : sources_) source->end();
  }
  return CaptureStatus::Running;
}

bool CaptureSession::triggerTimedOutLocked() const {
  if (!config_.trigger || trigger_fired_ || !armed_at_ms_) return false;
  const uint64_t timeout_s = config_.trigger->timeout_s;
  if (timeout_s == 0) return false;
  if (timeout_s > std::numeric_limits<uint64_t>::max() / 1000) return false;
  return config_.now_ms() - *armed_at_ms_ >= timeout_s * 1000;
}

}
