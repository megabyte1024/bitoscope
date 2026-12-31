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
#include <string>
#include <string_view>
#include <vector>

#include "arena_memory.h"
#include "block_supply_ahead.h"
#include "capture_extent.h"
#include "capture_failure.h"
#include "capture_plan.h"
#include "capture_snapshot.h"
#include "chunk_view.h"
#include "item_source.h"
#include "kept_range.h"
#include "pack_pool.h"
#include "raw_capture_buffer.h"
#include "reached_text.h"
#include "run_intake.h"
#include "session_status.h"
#include "trigger_request.h"
#include "trigger_search.h"
#include "window_assembler.h"
#include "window_store.h"

namespace bitoscope::capture {

inline constexpr uint64_t kTailRefreshMs = 50;

enum class KeptSamples {
  Whole,
  InDoubt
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

  void deviceStarted();

  std::expected<void, std::string> submit(const bitoscope::host::ChunkView& chunk);

  void requestStop();
  void requestKeepStop();
  void requestSessionStop() { session_stop_requested_.store(true, std::memory_order_release); }

  void failSource(uint64_t at_sample, uint64_t lost_samples, std::string_view reason);
  void sourceEnded();
  void sourceInvalid(std::string_view reason);
  void takingFailed(const std::exception_ptr& thrown, KeptSamples kept = KeptSamples::Whole) noexcept;

  CaptureStatus status();
  bool timedOutBeforeFirstChunk();
  std::expected<CaptureSummary, std::string> finish();
  std::expected<uint64_t, std::string> releaseUnusedMemory();
  std::expected<Reservation, std::string> releaseReservation();

  std::optional<CaptureFailure> failure() const;
  bool triggerTimedOut() const;
  uint64_t chunksReceived() const;
  uint64_t foreignChunks() const;
  CaptureProgress progress() const;

  std::optional<uint64_t> triggerOrigin() const;
  std::optional<uint64_t> triggerSampleIndex() const;
  std::vector<uint64_t> triggerReached() const;
  std::optional<std::string> triggerUnanswered() const;
  std::optional<std::string> triggerToldAfterEnd() const;
  bool triggerSourcesUsed() const;
  void letTriggerSourcesGo();

  CaptureExtent captureExtent() const;
  CaptureSnapshot snapshot() const { return published_.read(); }
  CaptureSnapshot snapshot(CaptureTail& tail) const { return published_.read(tail); }
  bool publishesTail() const { return tail_enabled_; }

  const RawCaptureBuffer& buffer() const { return store_.buffer(); }
  uint64_t memoryBytes() const { return buffer().memoryBytes(); }

  uint32_t windowPoolCapacityForTest() const { return assembler_.poolCapacityForTest(); }
  uint64_t windowBufferBytesForTest() const { return assembler_.poolStorageBytesForTest(); }
  uint32_t packSlotsForTest() const { return store_.storesAtOnce() ? 0 : store_.packersForTest()->depth(); }
  uint32_t packWorkersForTest() const { return store_.storesAtOnce() ? 0 : store_.packersForTest()->workers(); }
  uint64_t packScratchBytesForTest() const { return store_.storesAtOnce() ? 0 : store_.packersForTest()->scratchBytes(); }
  bool packersIdleForTest() const { return store_.allCommitted(); }
  bool waitsForBlockForTest() const { return config_.block_supply && config_.block_supply->waitsForTest(); }

 private:
  using Answer = std::expected<void, std::string>;

  CaptureSession(RawCaptureBuffer&& buffer, bitoscope::host::WindowAssembler&& assembler, std::optional<TriggerSearch> search,
      SessionConfig config);
  WindowStoreConfig storeConfig();
  Answer reserveTail();
  Answer startPackers();

  bool triggered() const { return search_.has_value(); }
  bool searching() const { return search_ && !search_->fired(); }
  uint64_t requestedSamples() const;
  uint64_t storeOrigin() const { return kept_ ? kept_->store_origin : 0; }

  bool stopAsked() const {
    return keep_stop_requested_.load(std::memory_order_acquire) || session_stop_requested_.load(std::memory_order_acquire);
  }
  bool waitsAbandoned() const { return abandon_waits_.load(std::memory_order_acquire); }

  Answer passOver(const bitoscope::host::ChunkView& chunk);
  std::optional<Answer> refuseUnlessNext(const bitoscope::host::ChunkView& chunk);
  std::optional<Answer> takeUnpacked(const bitoscope::host::ChunkView& chunk);
  std::optional<Answer> takeRuns(const bitoscope::host::ChunkView& chunk);
  Answer addRuns(const bitoscope::host::ChunkView& chunk);
  Answer arrivedUpTo(uint64_t end);

  void onWindow(bitoscope::host::WindowLease lease);
  Answer onRunWindow(const RunWindow& window);
  Answer searchRunWindow(const RunWindow& window);
  void store(bitoscope::host::WindowLease& lease);
  void store(const RunWindow& window);
  void afterStoring(uint64_t first_in_store, const WindowStore::Waited& stored);

  void flushTailLocked();
  void flushRunsLocked();
  void reachEndLocked();

  void settleOnHit(std::optional<uint64_t> hit);
  void keepAround(uint64_t trigger);
  void hearTriggerLocked();
  void sourceFailedLocked(const trigger_row::Problem& problem);
  void failTrigger(const trigger_row::Problem& problem);
  uint64_t answerNeededUpToLocked() const;
  bool awaitsTriggerLocked();
  bool awaitsEndOfDecodersLocked() const;

  template <typename Text>
  Answer fail(FailureKind kind, uint64_t sample_index, uint64_t lost, const Text& text);
  Answer reject(const bitoscope::host::ChunkView& chunk, std::string_view why, uint64_t at);
  void failInWindow(CaptureFailure failure);
  std::unexpected<std::string> recordStall(uint64_t sample, const std::string& what);
  void abandonWaits();

  void adoptStoreFailureLocked();
  std::string storeFailureTextLocked() const;
  std::optional<std::string> storeFailureNotYetToldLocked();

  bool memoryFullBeforeLocked(uint64_t sample) const;
  std::optional<uint64_t> endOfKeptLocked() const;
  bool keptEndsBeforeLocked(uint64_t sample) const;
  uint64_t missingLocked() const;
  std::string endedEarlyTextLocked() const;
  void judgeStreamEndLocked();

  CaptureStatus statusLocked();
  CaptureStatus observeLocked();
  void latchLocked(CaptureStatus end);
  void drainStoreLocked();
  CaptureSummary summaryLocked() const;

  CaptureExtent captureExtentLocked() const;
  std::optional<uint64_t> triggerSampleLocked() const;
  std::optional<uint64_t> triggerOriginLocked() const;
  void publishSnapshotLocked();
  void refreshTailLocked();

  mutable std::mutex mutex_;
  SessionConfig config_;
  std::optional<TriggerSearch> search_;
  std::optional<KeptRange> kept_;
  bitoscope::host::WaitLimit wait_limit_;
  bitoscope::host::WindowAssembler assembler_;
  bitoscope::host::WindowAssembler::WindowFn on_window_;
  std::optional<RunIntake> runs_;
  std::optional<bool> arrives_as_runs_;
  bool taking_ = false;

  uint64_t chunks_received_ = 0;
  uint64_t foreign_chunks_ = 0;
  uint64_t arrived_to_ = 0;
  bool seen_chunk_ = false;
  std::optional<uint64_t> last_activity_ms_;
  bool reached_ = false;

  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> keep_stop_requested_{false};
  std::atomic<bool> session_stop_requested_{false};
  std::atomic<bool> abandon_waits_{false};

  std::optional<CaptureFailure> failure_;
  std::optional<CaptureFailure> stream_end_;
  std::string window_failure_;
  bool store_failure_told_ = false;

  std::optional<CaptureStatus> latched_;
  std::optional<uint64_t> scanned_to_at_timeout_;
  bool timed_out_before_first_chunk_ = false;
  bool end_told_ = false;
  CaptureStatus end_ = CaptureStatus::Running;
  bool finished_ = false;
  std::expected<CaptureSummary, std::string> finish_result_;

  PublishedCaptureSnapshot published_;
  std::atomic<uint64_t> arena_used_bytes_{0};
  bool tail_enabled_ = false;
  std::optional<uint64_t> tail_refreshed_ms_;

  WindowStore store_;
};

}
