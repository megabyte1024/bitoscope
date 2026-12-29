/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "arena_memory.h"
#include "block_supply_ahead.h"
#include "capture_extent.h"
#include "capture_plan.h"
#include "capture_snapshot.h"
#include "chunk_view.h"
#include "item_source.h"
#include "pack_pool.h"
#include "raw_capture_buffer.h"
#include "reached_text.h"
#include "row_engine.h"
#include "run_window_assembler.h"
#include "stream_lag.h"
#include "trigger_request.h"
#include "window_assembler.h"

namespace bitoscope::capture {

inline constexpr uint64_t kTailRefreshMs = 50;

enum class CaptureStatus { Running, Complete, Full, Interrupted, TimedOut, Failed, Stopped };

enum class FailureKind {
  StartUpLoss,
  Gap,
  Dropped,
  Rejected,
  DriverIgnoresId,
  Trigger,
  TriggerShortfall,
  Stalled,
  EndedEarly,
  StoreError
};

enum class KeptSamples {
  Whole,
  InDoubt
};

struct CaptureFailure {
  FailureKind kind = FailureKind::Rejected;
  uint64_t sample_index = 0;
  uint64_t lost_samples = 0;
  std::string message;
};

struct SessionConfig {
  uint64_t inactivity_timeout_ms = 5000;
  std::function<uint64_t()> now_ms;
  uint64_t capture_id = 0;
  std::string driver_device_id;
  std::optional<bitoscope::trigger::TriggerRequest> trigger;
  std::vector<uint32_t> device_channels;
  std::vector<std::shared_ptr<trigger_items::ItemSource>> trigger_sources;
  uint64_t trigger_lag_samples = 0;
  std::optional<size_t> trigger_kept_bytes_for_test;
  uint32_t pack_workers = 0;
  PackPoolHooks pack_hooks_for_test;
  std::function<void()> before_history_summary_for_test;
  uint64_t buffer_wait_poll_ms = 10;
  uint32_t pack_depth_for_test = 0;
  bool live_tail = false;
  std::shared_ptr<BlockSupplyAhead> block_supply;
  std::shared_ptr<ArenaMemory> memory;
};

struct CaptureSummary {
  CaptureStatus end = CaptureStatus::Running;
  uint64_t requested_samples = 0;
  uint64_t stored_samples = 0;
  uint64_t not_stored_samples = 0;
  uint64_t shortfall_samples = 0;
  uint64_t capture_id = 0;
  uint64_t foreign_chunks = 0;
};

struct CaptureProgress {
  uint64_t requested_samples = 0;
  uint64_t arrived_samples = 0;
  uint64_t stored_samples = 0;
  uint64_t memory_used_bytes = 0;
  uint64_t memory_bytes = 0;
  bool armed = false;
  uint64_t armed_ms = 0;
  bool history_complete = false;
  trigger_row::StepCounts counts;
};

class CaptureSession {
 public:
  static std::expected<std::unique_ptr<CaptureSession>, std::string> create(RawCaptureBuffer&& buffer,
      SessionConfig config);

  ~CaptureSession();

  CaptureSession(const CaptureSession&) = delete;
  CaptureSession& operator=(const CaptureSession&) = delete;

  std::expected<void, std::string> submit(const bitoscope::host::ChunkView& chunk);

  void deviceStarted() {
    std::lock_guard lock(mutex_);
    last_activity_ms_ = config_.now_ms();
    armed_at_ms_ = last_activity_ms_;
  }

  uint64_t chunksReceived() const {
    std::lock_guard lock(mutex_);
    return chunks_received_;
  }

  uint64_t foreignChunks() const {
    std::lock_guard lock(mutex_);
    return foreign_chunks_;
  }

  bool timedOutBeforeFirstChunk() const {
    std::lock_guard lock(mutex_);
    return observeLocked() == CaptureStatus::TimedOut && timed_out_before_first_chunk_;
  }

  void requestStop() {
    stop_requested_.store(true, std::memory_order_release);
    abandonWaits();
  }

  void requestKeepStop() {
    keep_stop_requested_.store(true, std::memory_order_release);
    if (config_.block_supply) config_.block_supply->abandon();
  }

  void requestSessionStop() { session_stop_requested_.store(true, std::memory_order_release); }

  void failSource(uint64_t at_sample, uint64_t lost_samples, std::string_view reason);

  void sourceEnded();

  void sourceInvalid(std::string_view reason);

  void takingFailed(const std::exception_ptr& thrown, KeptSamples kept = KeptSamples::Whole) noexcept;

  CaptureStatus status();

  std::expected<CaptureSummary, std::string> finish();

  std::expected<uint64_t, std::string> releaseUnusedMemory() {
    std::lock_guard lock(mutex_);
    if (!finished_) return std::unexpected("capture session is not finished");
    return buffer_.releaseUnusedBlocks();
  }

  std::expected<Reservation, std::string> releaseReservation() {
    std::lock_guard lock(mutex_);
    if (!finished_) return std::unexpected("capture session is not finished");
    endHistoryPass();
    return buffer_.releaseReservation();
  }

  std::optional<CaptureFailure> failure() const {
    std::lock_guard lock(mutex_);
    adoptCommitFailureLocked();
    return failure_;
  }

  std::optional<uint64_t> triggerOrigin() const {
    std::lock_guard lock(mutex_);
    return trigger_origin_;
  }

  std::optional<uint64_t> triggerSampleIndex() const {
    std::lock_guard lock(mutex_);
    return trigger_sample_index_;
  }

  std::vector<uint64_t> triggerReached() const {
    std::lock_guard lock(mutex_);
    if (!trigger_) return {};
    const std::span<const uint64_t> reached = trigger_->reached();
    return {reached.begin(), reached.end()};
  }

  std::optional<std::string> triggerUnanswered() const {
    std::lock_guard lock(mutex_);
    return trigger_unanswered_;
  }

  std::optional<std::string> triggerToldAfterEnd() const {
    std::lock_guard lock(mutex_);
    return trigger_told_after_end_;
  }

  bool triggerSourcesUsed() const {
    std::lock_guard lock(mutex_);
    return sources_used_;
  }

  void letTriggerSourcesGo() {
    std::lock_guard lock(mutex_);
    letSourcesGoLocked();
  }

  CaptureExtent captureExtent() const {
    std::lock_guard lock(mutex_);
    auto commits = commitLockAfterSessionLock();
    return captureExtentLocked();
  }

  CaptureSnapshot snapshot() const { return published_.read(); }

  CaptureSnapshot snapshot(CaptureTail& tail) const { return published_.read(tail); }

  bool publishesTail() const { return tail_enabled_; }

  bool triggerTimedOut() const {
    std::lock_guard lock(mutex_);
    return !stop_requested_ && (latched_ ? latched_timeout_ : triggerTimedOutLocked());
  }

  CaptureProgress progress() const;

  const RawCaptureBuffer& buffer() const { return buffer_; }

  uint64_t memoryBytes() const { return buffer_.memoryBytes(); }

  uint32_t windowPoolCapacityForTest() const { return assembler_.poolCapacityForTest(); }

  uint32_t packSlotsForTest() const { return pack_pool_ ? pack_pool_->depth() : 0; }
  uint32_t packWorkersForTest() const { return pack_pool_ ? pack_pool_->workers() : 0; }
  uint64_t packScratchBytesForTest() const { return pack_pool_ ? pack_pool_->scratchBytes() : 0; }
  bool packersIdleForTest() const { return allCommitted(); }
  bool waitsForBlockForTest() const { return config_.block_supply && config_.block_supply->waitsForTest(); }
  uint64_t windowBufferBytesForTest() const { return assembler_.poolStorageBytesForTest(); }

 private:
  CaptureSession(RawCaptureBuffer&& buffer, bitoscope::host::WindowAssembler&& assembler,
      SessionConfig config, std::optional<trigger_row::RowEngine> trigger);

  bool triggered() const { return trigger_.has_value(); }

  void clipAndAppend(bitoscope::host::WindowLease& lease, uint64_t end);

  void store(bitoscope::host::WindowLease& lease);
  void store(const RunWindow& window);
  template <typename Dispatch>
  void handToPackers(uint64_t first_sample, const Dispatch& dispatch);
  template <typename Pack>
  void commitInline(const bitoscope::host::WindowInfo& info, const Pack& pack);

  template <typename Pack>
  void commitWindow(const bitoscope::host::WindowInfo& info, const Pack& pack);

  void commitPacked(const bitoscope::host::WindowInfo& info,
      const std::expected<PackedWindow, std::string>& packed);

  void recordOutcome(const bitoscope::host::WindowInfo& info,
      const std::expected<AppendOutcome, std::string>& stored);

  void recordPackingFailure(const bitoscope::host::WindowInfo& info, std::string_view why);

  void recordCommitFailure(FailureKind kind, const bitoscope::host::WindowInfo& info,
      std::string_view why);

  std::string commitFailureText(FailureKind kind, uint64_t sample, uint64_t samples,
      std::string_view why) const;

  void adoptCommitFailureLocked() const;

  template <typename Text>
  static void explain(CaptureFailure& failure, const Text& text) noexcept;

  static void nameFailure(CaptureFailure& failure) noexcept;

  std::optional<std::string> takeCommitErrorLocked();

  std::string commitErrorText() const {
    if (!commit_error_.empty()) return commit_error_;
    if (failure_ && failure_->kind == commit_failure_kind_) return failure_->message;
    return "window could not be stored, so nothing from it on is";
  }

  std::unique_lock<std::mutex> commitLockAfterSessionLock() const {
    return pack_pool_ ? pack_pool_->lockCommits() : std::unique_lock<std::mutex>();
  }

  bool allCommitted() const { return !pack_pool_ || pack_pool_->idle(); }

  bool commitFailed() const { return commit_failed_.load(std::memory_order_acquire); }

  bool memoryFullBeforeLocked(uint64_t sample) const;
  std::optional<uint64_t> endOfKeptLocked() const;
  bool keptEndsBeforeLocked(uint64_t sample) const;

  void onTriggeredWindow(bitoscope::host::WindowLease lease);

  std::expected<void, trigger_row::Problem> scanForTrigger(const bitoscope::host::WindowLease& window);

  void failTrigger(const trigger_row::Problem& problem);

  void giveToSources(const bitoscope::host::WindowLease& window);

  std::span<const trigger_items::SourceNews> takeFromSources();

  void letSourcesGoLocked();

  bool settleOnNews();

  void hearTriggerLocked();

  void sourceFailedLocked(const trigger_row::Problem& problem);

  bool triggerDecidedLocked() const;
  bool awaitsTriggerLocked() const;
  bool awaitsEndOfDecodersLocked() const;

  bool keepingStopAsked() const {
    return keep_stop_requested_.load(std::memory_order_acquire) || session_stop_requested_.load(std::memory_order_acquire);
  }

  void flushTailLocked();

  void reachEndLocked();

  uint64_t missingLocked() const;

  std::string endedEarlyTextLocked() const;

  void judgeStreamEndLocked();

  void settleOnHit(uint64_t trigger);

  void endHistoryPass() {
    history_stop_.store(true, std::memory_order_relaxed);
    if (history_pass_.joinable()) history_pass_.join();
  }

  static bool windowOutlastsTailRefresh(const CapturePlan& plan) {
    return uint64_t{plan.samplesPerWindow()} * 1'000'000 > kTailRefreshMs * plan.sampleRateMilliHz();
  }

  void refreshTailLocked();

  void publishSnapshotLocked() {
    published_.publish(captureExtentLocked(), trigger_origin_, trigger_sample_index_);
    arena_used_bytes_.store(buffer_.arenaUsedBytes(), std::memory_order_relaxed);
    if (config_.memory) config_.memory->holdsBuffers(bytesBesideBlocks());
  }

  uint64_t bytesBesideBlocks() const {
    return buffer_.bytesBesideBlocks() + assembler_.usedBufferBytes() + (pack_pool_ ? pack_pool_->usedScratchBytes() : 0);
  }

  CaptureExtent captureExtentLocked() const;

  void failInWindow(FailureKind kind, uint64_t sample_index, uint64_t lost, std::string message);

  void abandonWaits();

  std::unexpected<std::string> recordStall(uint64_t sample, const std::string& what);

  template <typename Text>
  std::expected<void, std::string> fail(FailureKind kind, uint64_t sample_index, uint64_t lost, const Text& text);

  std::expected<void, std::string> reject(const bitoscope::host::ChunkView& chunk, std::string_view why, uint64_t at);

  CaptureStatus statusLocked() const;

  CaptureStatus observeLocked() const;

  bool triggerTimedOutLocked() const;

  mutable std::mutex mutex_;
  RawCaptureBuffer buffer_;
  bitoscope::host::WindowAssembler assembler_;
  SessionConfig config_;
  bitoscope::host::WindowAssembler::WindowFn on_window_;
  std::optional<RunWindowAssembler> run_assembler_;
  std::optional<StreamLag> stream_lag_;
  RunPacking run_packing_ = RunPacking::AsPulses;
  bool runs_seen_ = false;
  bool canonical_seen_ = false;
  bool taking_ = false;
  std::vector<std::span<const uint8_t>> run_segments_;
  std::unique_ptr<bitoscope::host::WindowPool> trigger_scan_pool_;
  std::expected<void, std::string> submitRuns(const bitoscope::host::ChunkView& chunk);
  std::expected<void, std::string> appendRunWindow(const RunWindow& window);
  std::expected<void, std::string> storeRunWindow(const RunWindow& window, uint64_t origin, uint64_t end);
  std::expected<void, std::string> armRunWindow(const RunWindow& window);
  std::expected<bitoscope::host::WindowLease, std::string> triggerChannelsOf(const RunWindow& window);
  void flushRunsLocked();
  std::optional<trigger_row::RowEngine> trigger_;
  std::vector<std::span<const uint8_t>> trigger_lines_;
  std::vector<uint32_t> trigger_places_;
  std::vector<std::shared_ptr<trigger_items::ItemSource>> sources_;
  std::vector<std::vector<std::span<const uint8_t>>> source_lines_;
  std::vector<trigger_items::SourceNews> source_news_;
  bool sources_used_ = false;
  uint64_t trigger_scanned_to_ = 0;
  std::optional<uint64_t> trigger_hit_;
  mutable std::optional<std::string> trigger_unanswered_;
  std::optional<std::string> trigger_told_after_end_;
  mutable uint64_t scanned_to_at_timeout_ = 0;
  mutable std::optional<uint64_t> last_word_due_ms_;
  mutable uint64_t sources_ended_at_ = 0;
  mutable bool end_told_ = false;
  std::optional<CaptureFailure> stream_end_;
  std::optional<uint64_t> last_activity_ms_;
  std::optional<uint64_t> armed_at_ms_;
  uint64_t covered_ = 0;
  uint64_t next_expected_ = 0;
  bool seen_chunk_ = false;
  uint64_t foreign_chunks_ = 0;
  uint64_t chunks_received_ = 0;
  mutable std::optional<CaptureFailure> failure_;
  bool trigger_fired_ = false;
  std::optional<uint64_t> store_origin_;
  uint64_t front_offset_ = 0;
  uint64_t store_end_ = 0;
  std::optional<uint64_t> absolute_end_;
  std::optional<uint64_t> trigger_origin_;
  std::optional<uint64_t> trigger_sample_index_;
  bool reached_ = false;
  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> keep_stop_requested_{false};
  std::atomic<bool> session_stop_requested_{false};
  std::thread history_pass_;
  std::atomic<bool> history_stop_{false};
  std::atomic<bool> abandon_waits_{false};
  bitoscope::host::WaitLimit wait_limit_;
  bool finished_ = false;
  std::expected<CaptureSummary, std::string> finish_result_;
  mutable std::optional<CaptureStatus> latched_;
  mutable bool latched_timeout_ = false;
  mutable bool timed_out_before_first_chunk_ = false;
  CaptureStatus end_ = CaptureStatus::Running;
  std::atomic<bool> commit_failed_{false};
  FailureKind commit_failure_kind_ = FailureKind::StoreError;
  uint64_t commit_origin_ = 0;
  std::string commit_error_;
  bool commit_error_reported_ = false;
  bool cut_by_stop_ = false;
  mutable std::optional<CaptureFailure> commit_failure_;
  uint64_t skipped_samples_ = 0;
  std::string window_failure_;
  uint64_t inline_seq_ = 0;
  PublishedCaptureSnapshot published_;
  std::atomic<uint64_t> arena_used_bytes_{0};
  bool tail_enabled_ = false;
  std::optional<uint64_t> tail_refreshed_ms_;
  std::unique_ptr<PackPool> pack_pool_;
};

}
