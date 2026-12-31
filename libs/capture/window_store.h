/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "block_supply_ahead.h"
#include "capture_failure.h"
#include "pack_pool.h"
#include "raw_capture_buffer.h"
#include "run_window.h"
#include "sample_window.h"

namespace bitoscope::capture {

struct WindowStoreConfig {
  std::shared_ptr<BlockSupplyAhead> block_supply;
  uint64_t pre_trigger_samples = 0;
  std::function<bool()> stop_asked;
  std::function<void()> committed;
  decltype(PackPoolHooks::alter_packed) alter_packed_for_test;
  std::function<void()> before_history_summary_for_test;
};

class WindowStore {
 public:
  using Waited = std::expected<void, host::WaitEnd>;

  WindowStore(RawCaptureBuffer&& buffer, WindowStoreConfig config);
  ~WindowStore();
  WindowStore(const WindowStore&) = delete;
  WindowStore& operator=(const WindowStore&) = delete;

  std::expected<void, std::string> startPackers(PackPoolConfig packers);
  std::expected<void, std::string> reserveForRuns();

  bool storesAtOnce() const { return pool_ == nullptr; }
  Waited store(host::WindowLease& lease, const host::WaitLimit& limit);
  Waited store(const RunWindow& window, RunPacking packing, const host::WaitLimit& limit);
  Waited drain(const host::WaitLimit& limit);
  bool allCommitted() const { return !pool_ || pool_->idle(); }

  void wakeWaiters();
  void dropWindowsInFlight();
  void releasePackers();

  [[nodiscard]] std::unique_lock<std::mutex> lockCommits() const;

  bool failed() const { return failed_.load(std::memory_order_acquire); }
  FailureKind failureKind() const { return failure_kind_; }
  std::string_view failureText() const { return failure_text_; }
  std::optional<CaptureFailure> takeFailure();
  std::optional<CaptureFailure> failureNotTaken() const;

  bool memoryFull() const { return buffer_.overflowSamples() != 0; }
  std::optional<uint64_t> storedWhenMemoryFilled() const;
  uint64_t samplesNotStored() const { return buffer_.overflowSamples() + skipped_samples_; }

  LiveHistory liveHistory() const;
  std::expected<uint64_t, std::string> settleHistory(uint64_t begin, uint64_t end);
  void summarizeHistory();

  std::expected<void, std::string> finalize();
  std::expected<uint64_t, std::string> releaseUnusedBlocks() { return buffer_.releaseUnusedBlocks(); }
  std::expected<Reservation, std::string> releaseReservation();

  const RawCaptureBuffer& buffer() const { return buffer_; }
  uint64_t bytesBesideBlocks() const { return buffer_.bytesBesideBlocks() + (pool_ ? pool_->usedScratchBytes() : 0); }

  const PackPool* packersForTest() const { return pool_.get(); }

 private:
  template <typename Dispatch>
  Waited handToPackers(const host::WaitLimit& limit, const Dispatch& dispatch);
  template <typename Pack>
  void commitInline(const host::WindowInfo& info, const Pack& pack);
  template <typename Pack>
  void commit(const host::WindowInfo& info, const Pack& pack);

  void recordOutcome(const host::WindowInfo& info, const std::expected<AppendOutcome, std::string>& stored);
  void recordPackingFailure(const host::WindowInfo& info, std::string_view why);
  void recordFailure(FailureKind kind, const host::WindowInfo& info, std::string_view why);

  void endHistorySummary();

  RawCaptureBuffer buffer_;
  WindowStoreConfig config_;
  std::atomic<bool> failed_{false};
  FailureKind failure_kind_ = FailureKind::StoreError;
  std::string failure_text_;
  std::optional<CaptureFailure> failure_to_take_;
  uint64_t stream_sample_of_store_start_ = 0;
  bool cut_by_stop_ = false;
  uint64_t skipped_samples_ = 0;
  uint64_t inline_windows_ = 0;
  std::thread history_summary_;
  std::atomic<bool> history_summary_unwanted_{false};
  std::unique_ptr<PackPool> pool_;
};

}
