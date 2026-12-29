/*
 * SPDX-License-Identifier: MIT
 */

#include "pack_pool.h"

#include <algorithm>
#include <exception>
#include <format>
#include <new>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace bitoscope::capture {

std::string describeThrown(const std::exception_ptr& thrown, std::string_view doing) noexcept {
  try {
    try {
      std::rethrow_exception(thrown);
    } catch (const std::exception& e) {
      return std::format("{} threw: {}", doing, e.what());
    } catch (...) {
      return std::format("{} threw something that is not exception", doing);
    }
  } catch (...) {
    return {};
  }
}

std::expected<std::unique_ptr<PackPool>, std::string> PackPool::create(
    const RawCaptureBuffer& buffer, PackPoolConfig config, CommitFn commit) {
  if (config.workers == 0) return std::unexpected("pack pool needs at least one worker");
  if (!commit) return std::unexpected("pack pool needs commit function");
  const uint64_t depth = config.depth != 0 ? config.depth : packPoolDepth(config.workers);
  const CapturePlan& plan = buffer.plan();

  std::unique_ptr<PackPool> pool;
  try {
    pool.reset(new PackPool(buffer, std::move(config.hooks), std::move(config.prepare), std::move(commit)));
    pool->slots_.reserve(static_cast<size_t>(depth));
    for (uint64_t i = 0; i < depth; ++i) {
      auto scratch = PackScratch::create(plan.channels(), plan.samplesPerWindow(), buffer.hasPyramid());
      if (!scratch) {
        return std::unexpected(std::format("cannot make pack pool's {} in-flight windows: {}",
                                           depth, scratch.error()));
      }
      pool->slots_.emplace_back();
      pool->slots_.back().scratch = std::move(*scratch);
    }
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format(
        "out of memory making pack pool's {} in-flight windows of {} channels", depth,
        plan.channels()));
  } catch (const std::length_error&) {
    return std::unexpected(std::format(
        "cannot make {} in-flight windows: more memory than this platform can address", depth));
  }

  try {
    pool->threads_.reserve(config.workers);
    for (uint32_t i = 0; i < config.workers; ++i) {
      pool->threads_.emplace_back([p = pool.get()] { p->run(); });
    }
  } catch (const std::system_error& e) {
    pool->stop();
    return std::unexpected(
        std::format("cannot start pack pool's {} workers: {}", config.workers, e.what()));
  } catch (const std::bad_alloc&) {
    pool->stop();
    return std::unexpected(
        std::format("out of memory starting pack pool's {} workers", config.workers));
  }
  return pool;
}

PackPool::PackPool(const RawCaptureBuffer& buffer, PackPoolHooks hooks, PackPrepareFn prepare, CommitFn commit)
    : buffer_(buffer), hooks_(std::move(hooks)), prepare_(std::move(prepare)), commit_(std::move(commit)) {}

PackPool::~PackPool() { stop(); }

void PackPool::stop() {
  {
    std::lock_guard lock(state_mutex_);
    stopping_ = true;
  }
  work_cv_.notify_all();
  slot_cv_.notify_all();
  for (std::thread& t : threads_) {
    if (t.joinable()) t.join();
  }
}

void PackPool::abandon() {
  stop();
  std::lock_guard lock(state_mutex_);
  for (Slot& slot : slots_) {
    if (slot.state == SlotState::Queued || slot.state == SlotState::Packed) {
      slot.lease = bitoscope::host::WindowLease{};
    }
  }
}

void PackPool::release() {
  stop();
  threads_.clear();
  std::lock_guard lock(state_mutex_);
  for (Slot& slot : slots_) {
    slot.lease = bitoscope::host::WindowLease{};
    slot.runs = HeldRunWindow{};
    slot.scratch = PackScratch{};
    slot.result = std::unexpected(std::string());
  }
}

void PackPool::wakeWaiters() {
  { std::lock_guard lock(state_mutex_); }
  slot_cv_.notify_all();
}

std::expected<uint64_t, bitoscope::host::WaitEnd> PackPool::dispatch(
    bitoscope::host::WindowLease lease, const bitoscope::host::WaitLimit& limit) {
  return dispatchFilled(limit, [&lease](Slot& slot) {
    slot.info = lease.valid() ? lease.info() : bitoscope::host::WindowInfo{};
    slot.lease = std::move(lease);
    slot.runs_held.reset();
  });
}

std::expected<void, std::string> PackPool::reserveForRuns() {
  std::lock_guard lock(state_mutex_);
  const CapturePlan& plan = buffer_.plan();
  for (Slot& slot : slots_) {
    if (auto reserved = slot.runs.reserve(plan.channels(), plan.samplesPerWindow()); !reserved) return reserved;
  }
  return {};
}

std::expected<uint64_t, bitoscope::host::WaitEnd> PackPool::dispatch(
    const RunWindow& window, RunPacking packing, const bitoscope::host::WaitLimit& limit) {
  return dispatchFilled(limit, [&](Slot& slot) {
    slot.info = bitoscope::host::WindowInfo{};
    slot.info.first_sample_index = window.first_sample;
    slot.info.sample_rate_milli_hz = buffer_.plan().sampleRateMilliHz();
    slot.info.num_channels = static_cast<uint32_t>(window.channels.size());
    slot.info.num_samples = window.kept_samples;
    slot.run_packing = packing;
    slot.runs_held = slot.runs.hold(window);
  });
}

template <typename Fill>
std::expected<uint64_t, bitoscope::host::WaitEnd> PackPool::dispatchFilled(
    const bitoscope::host::WaitLimit& limit, const Fill& fill) {
  using bitoscope::host::WaitEnd;
  std::unique_lock lock(state_mutex_);
  const uint64_t seq = next_dispatch_;
  Slot& slot = slots_[static_cast<size_t>(seq % slots_.size())];
  if (slot.state != SlotState::Free) {
    const uint64_t started = limit.startedAt();
    for (;;) {
      slot_cv_.wait_for(lock, limit.poll, [&] {
        return slot.state == SlotState::Free || stopping_ || limit.abandoned();
      });
      if (slot.state == SlotState::Free && !stopping_) break;
      if (stopping_ || limit.abandoned()) {
        lock.unlock();
        return std::unexpected(WaitEnd::Abandoned);
      }
      if (limit.expired(started)) {
        lock.unlock();
        return std::unexpected(WaitEnd::TimedOut);
      }
    }
  }
  if (stopping_) {
    lock.unlock();
    return std::unexpected(WaitEnd::Abandoned);
  }
  fill(slot);
  slot.seq = seq;
  slot.state = SlotState::Queued;
  ++next_dispatch_;
  lock.unlock();
  work_cv_.notify_one();
  return seq;
}

std::expected<void, bitoscope::host::WaitEnd> PackPool::drain(
    const bitoscope::host::WaitLimit& limit) {
  using bitoscope::host::WaitEnd;
  std::unique_lock lock(state_mutex_);
  std::optional<uint64_t> started;
  for (;;) {
    if (committed_ == next_dispatch_) return {};
    if (stopping_ || limit.abandoned()) return std::unexpected(WaitEnd::Abandoned);
    if (!started) started = limit.startedAt();
    if (limit.expired(*started)) return std::unexpected(WaitEnd::TimedOut);
    slot_cv_.wait_for(lock, limit.poll, [&] {
      return committed_ == next_dispatch_ || stopping_ || limit.abandoned();
    });
  }
}

std::expected<PackedWindow, std::string> PackPool::packRuns(Slot& slot) const {
  if (!*slot.runs_held) return std::unexpected(slot.runs_held->error());
  return buffer_.packRunWindow(slot.runs.window(), slot.scratch, slot.run_packing);
}

std::expected<PackedWindow, std::string> PackPool::packLease(uint64_t seq, Slot& slot) const {
  if (prepare_) {
    if (auto prepared = prepare_(seq, slot.lease); !prepared) return std::unexpected(std::move(prepared.error()));
  }
  return buffer_.packWindow(slot.lease, slot.scratch);
}

void PackPool::run() {
  for (;;) {
    Slot* slot = nullptr;
    uint64_t seq = 0;
    {
      std::unique_lock lock(state_mutex_);
      work_cv_.wait(lock, [&] { return stopping_ || next_take_ < next_dispatch_; });
      if (stopping_) return;
      seq = next_take_++;
      slot = &slots_[static_cast<size_t>(seq % slots_.size())];
      slot->state = SlotState::Packing;
    }

    try {
      if (hooks_.before_pack) hooks_.before_pack(seq);
      slot->result = slot->runs_held ? packRuns(*slot) : packLease(seq, *slot);
      if (hooks_.alter_packed) hooks_.alter_packed(seq, slot->result);
    } catch (...) {
      slot->result = std::unexpected(describeThrown(std::current_exception(), "packing it"));
    }
    {
      std::lock_guard lock(state_mutex_);
      slot->state = SlotState::Packed;
    }
    try {
      if (hooks_.after_packed) hooks_.after_packed(seq);
    } catch (...) {
    }
    commitReady();
  }
}

void PackPool::commitReady() {
  std::lock_guard commit(commit_mutex_);
  for (;;) {
    Slot* slot = nullptr;
    {
      std::lock_guard lock(state_mutex_);
      if (stopping_ || commit_halted_) return;
      Slot& next = slots_[static_cast<size_t>(committed_ % slots_.size())];
      if (next.state != SlotState::Packed || next.seq != committed_) return;
      slot = &next;
    }
    try {
      commit_(slot->info, slot->result);
    } catch (...) {
      std::lock_guard lock(state_mutex_);
      commit_halted_ = true;
      return;
    }
    slot->lease = bitoscope::host::WindowLease{};
    {
      std::lock_guard lock(state_mutex_);
      slot->state = SlotState::Free;
      ++committed_;
    }
    slot_cv_.notify_all();
  }
}

bool PackPool::idle() const {
  std::lock_guard lock(state_mutex_);
  return committed_ == next_dispatch_;
}

std::unique_lock<std::mutex> PackPool::lockCommits() const {
  return std::unique_lock<std::mutex>(commit_mutex_);
}

uint64_t PackPool::dispatched() const {
  std::lock_guard lock(state_mutex_);
  return next_dispatch_;
}

uint64_t PackPool::scratchBytes() const {
  std::lock_guard lock(state_mutex_);
  uint64_t bytes = 0;
  for (const Slot& slot : slots_) bytes += slot.scratch.heldBytes();
  return bytes;
}

uint64_t PackPool::usedScratchBytes() const {
  std::lock_guard lock(state_mutex_);
  const uint64_t used = (std::min)(next_dispatch_, uint64_t{slots_.size()});
  uint64_t bytes = 0;
  for (uint64_t i = 0; i < used; ++i) {
    const Slot& slot = slots_[static_cast<size_t>(i)];
    bytes += slot.scratch.roomBytes() + slot.runs.roomBytes();
  }
  return bytes;
}

uint64_t PackPool::committed() const {
  std::lock_guard lock(state_mutex_);
  return committed_;
}

}
