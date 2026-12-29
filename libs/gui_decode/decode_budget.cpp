/*
 * SPDX-License-Identifier: MIT
 */

#include "decode_budget.h"

#include <algorithm>
#include <format>
#include <new>
#include <string_view>
#include <utility>

#include "capture_plan.h"
#include "memory_ledger.h"
#include "numbers_as_text.h"
#include "spec_display.h"

namespace bitoscope::gui_decode {

using display_text::withThousands;

LockedMemory::LockedMemory(std::shared_ptr<annotation_groups::AnnotationMemory> counter)
    : counter_(std::move(counter)) {}

std::uint64_t LockedMemory::sharedBytes() {
  std::lock_guard<std::mutex> lock(mutex_);
  return sharedBytesLocked();
}

std::uint64_t LockedMemory::sharedBytesLocked() const {
  std::uint64_t bytes = 0;
  for (const MemoryShare* share : shares_) bytes += share->refused_ ? 0 : share->held_;
  return bytes;
}

void LockedMemory::mayStillTake(std::uint64_t bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (left_ && *left_ <= bytes) return;
  left_ = bytes;
  loweredTo_ = sharedBytesLocked() + bytes;
}

std::uint64_t LockedMemory::limitWithin(std::uint64_t budgetBytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  return left_ ? (std::min)(budgetBytes, loweredTo_) : budgetBytes;
}

bool LockedMemory::acquireLocked(std::size_t bytes) {
  if (left_ && bytes > *left_) return false;
  if (!counter_->acquire(bytes)) return false;
  if (left_) *left_ -= bytes;
  return true;
}

void LockedMemory::releaseLocked(std::uint64_t bytes) {
  counter_->release(static_cast<std::size_t>(bytes));
  if (left_) *left_ += bytes;
}

MemoryShare::MemoryShare(LockedMemory& memory, Kind kind) : memory_(memory), kind_(kind) {
  std::lock_guard<std::mutex> lock(memory_.mutex_);
  memory_.shares_.push_back(this);
}

MemoryShare::~MemoryShare() {
  std::lock_guard<std::mutex> lock(memory_.mutex_);
  std::erase(memory_.shares_, this);
}

void MemoryShare::giveBack() {
  std::lock_guard<std::mutex> lock(memory_.mutex_);
  giveBackLocked();
}

void MemoryShare::giveBackLocked() {
  if (refused_) return;
  refused_ = true;
  memory_.releaseLocked(held_);
}

bool MemoryShare::acquire(std::size_t bytes) {
  std::lock_guard<std::mutex> lock(memory_.mutex_);
  if (refused_) return false;
  try {
    bool granted = memory_.acquireLocked(bytes);
    if (!granted && kind_ == Kind::Result) {
      for (MemoryShare* share : memory_.shares_) {
        if (share->kind_ == Kind::Snapshot) share->giveBackLocked();
      }
      granted = memory_.acquireLocked(bytes);
    }
    if (!granted) {
      giveBackLocked();
      return false;
    }
  } catch (const std::bad_alloc&) {
    giveBackLocked();
    throw;
  }
  held_ += bytes;
  return true;
}

void MemoryShare::release(std::size_t bytes) {
  std::lock_guard<std::mutex> lock(memory_.mutex_);
  held_ -= bytes;
  if (!refused_) memory_.releaseLocked(bytes);
}

namespace {

std::string mib(std::uint64_t bytes) { return capture::plan_detail::withThousands(bytes / kMiB); }

}

std::expected<std::uint64_t, std::string> liveDecoderBudgetBytes(std::optional<std::uint64_t> environmentMib,
                                                                 std::uint64_t preferenceMib, std::uint64_t freeBytes,
                                                                 std::uint64_t capturesStillNeed) {
  if (capturesStillNeed == 0) return decoderBudgetBytes(environmentMib, preferenceMib, freeBytes);
  const std::uint64_t could =
    annotation_groups::halfInWholeMib(freeBytes > capturesStillNeed ? freeBytes - capturesStillNeed : 0);
  if (const auto named = annotation_groups::namedBudgetBytes(environmentMib, preferenceMib)) {
    if (*named <= could) return *named;
    return std::unexpected(std::format("decoding starts when capture ends: decoder budget of {} MiB is more than {} "
                                       "MiB decoded results may hold beside memory capture still needs",
                                       mib(*named), mib(could)));
  }
  if (could < kMinimumAutomaticBudgetBytes) {
    return std::unexpected(std::format("decoding starts when capture ends: beside memory capture still needs, decoded "
                                       "results could hold {} MiB, less than {} MiB minimum",
                                       mib(could), mib(kMinimumAutomaticBudgetBytes)));
  }
  return could;
}

std::expected<std::uint64_t, std::string> liveRunBudget(const capture::MemoryLedger& ledger,
                                                        std::optional<std::uint64_t> environmentMib,
                                                        std::uint64_t preferenceMib, std::uint64_t comingBackBytes) {
  const auto free = ledger.freeMemory(comingBackBytes);
  if (!free) return std::unexpected(std::format("decoding starts when capture ends: could not read free RAM: {}",
                                                free.error()));
  return liveDecoderBudgetBytes(environmentMib, preferenceMib, free->bytes, free->promised);
}

std::uint64_t roomBesideCaptures(const capture::MemoryLedger& ledger, std::uint64_t comingBackBytes) {
  const auto free = ledger.freeMemory(comingBackBytes);
  return (std::max)(free ? annotation_groups::halfInWholeMib(free->left()) : 0, kMinimumAutomaticBudgetBytes);
}

std::uint64_t endedCaptureRunBudget(const capture::MemoryLedger& ledger, std::optional<std::uint64_t> environmentMib,
                                    std::uint64_t preferenceMib, std::uint64_t comingBackBytes) {
  const auto free = ledger.freeMemory(comingBackBytes);
  const std::uint64_t alone = decoderBudgetBytes(environmentMib, preferenceMib,
                                                 free ? std::optional<std::uint64_t>(free->bytes) : std::nullopt);
  if (!free) return alone;
  return liveDecoderBudgetBytes(environmentMib, preferenceMib, free->bytes, free->promised)
    .value_or((std::min)(alone, kMinimumAutomaticBudgetBytes));
}

std::string decodedResultsMayHoldText(std::uint64_t budgetBytes) {
  return std::format("decoded results may hold {} MiB", mib(budgetBytes));
}

std::string budgetFailureText(const decode::Decoder& decoder, const annotation_groups::GroupsRefusal& refusal,
                              std::uint64_t budgetBytes) {
  constexpr std::string_view advice = "bind fewer channels, shorten capture or ";
  const std::string name = decode::displayOf(decoder);
  if (refusal.reason == annotation_groups::GroupsRefusal::Reason::OutOfMemory) {
    return std::format("{} result ran out of memory: stopped at {} annotations; {}close other programs", name,
                       withThousands(refusal.stored), advice);
  }
  return std::format(
    "{} result needs more memory than decoder budget ({} MiB): stopped at {} annotations; {}raise "
    "decoderMemoryBudgetMib in preferences",
    name, withThousands(budgetBytes / kMiB), withThousands(refusal.stored), advice);
}

}
