/*
 * SPDX-License-Identifier: MIT
 */

#include "window_store.h"

#include <exception>
#include <format>
#include <system_error>
#include <utility>

namespace bitoscope::capture {

namespace {

std::string noRoomForHistoryText(uint64_t sample, uint64_t samples, uint64_t pre_trigger_samples) {
  return std::format(
      "memory for capture cannot hold pre-trigger history: window at sample "
      "{} ({} samples) found no room in it while trigger was awaited, so {} samples "
      "before trigger cannot be kept whatever data; nothing is saved - use shorter "
      "pre-trigger, lower rate, fewer channels, or larger memory budget",
      sample, samples, pre_trigger_samples);
}

}

WindowStore::WindowStore(RawCaptureBuffer&& buffer, WindowStoreConfig config)
    : buffer_(std::move(buffer)), config_(std::move(config)) {}

WindowStore::~WindowStore() {
  endHistorySummary();
  if (config_.block_supply) config_.block_supply->abandon();
  dropWindowsInFlight();
}

std::expected<void, std::string> WindowStore::startPackers(PackPoolConfig packers) {
  auto pool = PackPool::create(buffer_, std::move(packers),
                               [this](const host::WindowInfo& info, const std::expected<PackedWindow, std::string>& packed) {
                                 commit(info, [&packed]() -> const auto& { return packed; });
                               });
  if (!pool) return std::unexpected(pool.error());
  pool_ = std::move(*pool);
  return {};
}

std::expected<void, std::string> WindowStore::reserveForRuns() {
  if (!pool_) return {};
  return pool_->reserveForRuns();
}

template <typename Dispatch>
WindowStore::Waited WindowStore::handToPackers(const host::WaitLimit& limit, const Dispatch& dispatch) {
  if (limit.abandoned()) return std::unexpected(host::WaitEnd::Abandoned);
  if (const auto dispatched = dispatch(); !dispatched) return std::unexpected(dispatched.error());
  return {};
}

WindowStore::Waited WindowStore::store(host::WindowLease& lease, const host::WaitLimit& limit) {
  if (pool_) return handToPackers(limit, [&] { return pool_->dispatch(std::move(lease), limit); });
  commitInline(lease.info(), [&] { return buffer_.packForAppend(lease); });
  return {};
}

WindowStore::Waited WindowStore::store(const RunWindow& window, RunPacking packing, const host::WaitLimit& limit) {
  if (pool_) return handToPackers(limit, [&] { return pool_->dispatch(window, packing, limit); });
  host::WindowInfo info;
  info.first_sample_index = window.first_sample;
  info.num_samples = window.kept_samples;
  commitInline(info, [&] { return buffer_.packForAppend(window, packing); });
  return {};
}

template <typename Pack>
void WindowStore::commitInline(const host::WindowInfo& info, const Pack& pack) {
  const uint64_t window = inline_windows_++;
  commit(info, [&] {
    auto packed = pack();
    if (config_.alter_packed_for_test) config_.alter_packed_for_test(window, packed);
    return packed;
  });
}

template <typename Pack>
void WindowStore::commit(const host::WindowInfo& info, const Pack& pack) {
  const bool would_leave_gap = memoryFull();
  if (would_leave_gap || cut_by_stop_) {
    skipped_samples_ += info.num_samples;
    return;
  }
  if (failed()) return;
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
      recordFailure(FailureKind::StoreError, info, why);
    } else {
      recordPackingFailure(info, why);
    }
  }
  config_.committed();
}

void WindowStore::recordOutcome(const host::WindowInfo& info, const std::expected<AppendOutcome, std::string>& stored) {
  if (!stored) {
    recordFailure(FailureKind::StoreError, info, stored.error());
  } else if (*stored == AppendOutcome::NoRoomWhileArmed) {
    recordFailure(FailureKind::TriggerShortfall, info, {});
  } else if (*stored == AppendOutcome::Stopped) {
    cut_by_stop_ = true;
  }
}

void WindowStore::recordPackingFailure(const host::WindowInfo& info, std::string_view why) {
  if (!config_.stop_asked()) return recordFailure(FailureKind::StoreError, info, why);
  cut_by_stop_ = true;
  skipped_samples_ += info.num_samples;
}

void WindowStore::recordFailure(FailureKind kind, const host::WindowInfo& info, std::string_view why) {
  failed_.store(true, std::memory_order_release);
  failure_kind_ = kind;
  const uint64_t first = info.first_sample_index + stream_sample_of_store_start_;
  const uint64_t samples = info.num_samples;
  try {
    failure_to_take_ = CaptureFailure{kind, first, samples,
                                      kind == FailureKind::TriggerShortfall
                                          ? noRoomForHistoryText(first, samples, config_.pre_trigger_samples)
                                          : windowNotStoredText(first, samples, why)};
    failure_text_ = failure_to_take_->message;
  } catch (...) {
    if (!failure_to_take_) failure_to_take_.emplace();
    failure_to_take_->kind = kind;
    failure_to_take_->sample_index = first;
    failure_to_take_->lost_samples = samples;
  }
}

std::optional<CaptureFailure> WindowStore::takeFailure() {
  if (!failed()) return std::nullopt;
  auto commits = lockCommits();
  return std::exchange(failure_to_take_, std::nullopt);
}

std::optional<CaptureFailure> WindowStore::failureNotTaken() const {
  if (!failed()) return std::nullopt;
  auto commits = lockCommits();
  return failure_to_take_;
}

std::optional<uint64_t> WindowStore::storedWhenMemoryFilled() const {
  if (!memoryFull()) return std::nullopt;
  auto commits = lockCommits();
  if (cut_by_stop_) return std::nullopt;
  return buffer_.storedSamples();
}

std::unique_lock<std::mutex> WindowStore::lockCommits() const {
  return pool_ ? pool_->lockCommits() : std::unique_lock<std::mutex>();
}

WindowStore::Waited WindowStore::drain(const host::WaitLimit& limit) {
  if (!pool_) return {};
  return pool_->drain(limit);
}

LiveHistory WindowStore::liveHistory() const {
  auto commits = lockCommits();
  return buffer_.liveHistory();
}

std::expected<uint64_t, std::string> WindowStore::settleHistory(uint64_t begin, uint64_t end) {
  auto commits = lockCommits();
  auto settled = buffer_.settleHistory(begin, end);
  if (settled) stream_sample_of_store_start_ = *settled;
  return settled;
}

void WindowStore::summarizeHistory() {
  if (!buffer_.hasPyramid()) return;
  try {
    history_summary_ = std::thread([this] {
      if (config_.before_history_summary_for_test) config_.before_history_summary_for_test();
      (void)buffer_.summarizeHistory(history_summary_unwanted_);
    });
  } catch (const std::system_error& e) {
    (void)buffer_.failHistorySummary(std::format("its thread could not start: {}", e.what()));
  }
}

void WindowStore::endHistorySummary() {
  history_summary_unwanted_.store(true, std::memory_order_relaxed);
  if (history_summary_.joinable()) history_summary_.join();
}

std::expected<void, std::string> WindowStore::finalize() {
  if (auto done = buffer_.finalize(); !done) return done;
  if (config_.block_supply) config_.block_supply->close();
  return {};
}

void WindowStore::releasePackers() {
  if (pool_) pool_->release();
}

std::expected<Reservation, std::string> WindowStore::releaseReservation() {
  endHistorySummary();
  return buffer_.releaseReservation();
}

void WindowStore::wakeWaiters() {
  history_summary_unwanted_.store(true, std::memory_order_relaxed);
  if (pool_) pool_->wakeWaiters();
  if (config_.block_supply) config_.block_supply->abandon();
}

void WindowStore::dropWindowsInFlight() {
  if (pool_) pool_->abandon();
}

}
