/*
 * SPDX-License-Identifier: MIT
 */

#include "memory_ledger.h"

#include <algorithm>
#include <utility>

namespace bitoscope::capture {

namespace {

constexpr std::string_view kBesideCaptures = "free RAM beside what running captures still need";

}

MemoryLedger::MemoryLedger(std::unique_ptr<MemoryProbe> system) : system_(std::move(system)) {}

std::expected<FreeMemory, std::string> MemoryLedger::freeMemory(uint64_t coming_back) const {
  return freeFor(nullptr, coming_back);
}

std::expected<FreeMemory, std::string> MemoryLedger::freeFor(const CaptureMemory* capture, uint64_t coming_back) const {
  const auto free_now = system_->freePhysicalBytes();
  if (!free_now) return std::unexpected(free_now.error());
  FreeMemory free{*free_now, 0};
  if (coming_back != 0) {
    const auto total = system_->totalPhysicalBytes();
    if (!total) return std::unexpected(total.error());
    free.bytes += (std::min)(coming_back, *total > *free_now ? *total - *free_now : 0);
  }
  const std::lock_guard lock(mutex_);
  for (const CaptureMemory* earlier : captures_) {
    if (earlier == capture) break;
    free.promised += earlier->stillNeededBytes();
  }
  return free;
}

std::expected<uint64_t, std::string> MemoryLedger::totalPhysicalBytes() const { return system_->totalPhysicalBytes(); }

CaptureMemory::CaptureMemory(std::shared_ptr<MemoryLedger> ledger, uint64_t promised_bytes)
    : ledger_(std::move(ledger)), promised_bytes_(promised_bytes) {
  const std::lock_guard lock(ledger_->mutex_);
  ledger_->captures_.push_back(this);
}

CaptureMemory::~CaptureMemory() { ended(); }

std::expected<uint64_t, std::string> CaptureMemory::freePhysicalBytes() {
  const auto free = ledger_->freeFor(this, 0);
  if (!free) return std::unexpected(free.error());
  beside_others_.store(free->promised != 0, std::memory_order_relaxed);
  return free->left();
}

std::expected<uint64_t, std::string> CaptureMemory::totalPhysicalBytes() { return ledger_->totalPhysicalBytes(); }

std::string_view CaptureMemory::freeIsCalled() const {
  return beside_others_.load(std::memory_order_relaxed) ? kBesideCaptures : MemoryProbe::freeIsCalled();
}

void CaptureMemory::takes(std::shared_ptr<const ArenaMemory> arena) {
  const std::lock_guard lock(ledger_->mutex_);
  arena_ = std::move(arena);
}

void CaptureMemory::ended() {
  const std::lock_guard lock(ledger_->mutex_);
  std::erase(ledger_->captures_, this);
}

uint64_t CaptureMemory::stillNeededBytes() const { return arena_ ? arena_->stillNeededBytes() : promised_bytes_; }

MemoryBesideCaptures::MemoryBesideCaptures(std::shared_ptr<const MemoryLedger> ledger, uint64_t coming_back)
    : ledger_(std::move(ledger)), coming_back_(coming_back) {}

std::expected<uint64_t, std::string> MemoryBesideCaptures::freePhysicalBytes() {
  const auto free = ledger_->freeMemory(coming_back_);
  if (!free) return std::unexpected(free.error());
  beside_captures_.store(free->promised != 0, std::memory_order_relaxed);
  return free->left();
}

std::expected<uint64_t, std::string> MemoryBesideCaptures::totalPhysicalBytes() { return ledger_->totalPhysicalBytes(); }

std::string_view MemoryBesideCaptures::freeIsCalled() const {
  return beside_captures_.load(std::memory_order_relaxed) ? kBesideCaptures : MemoryProbe::freeIsCalled();
}

}
