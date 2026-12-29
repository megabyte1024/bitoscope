/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "arena_memory.h"
#include "memory_probe.h"

namespace bitoscope::capture {

class CaptureMemory;

struct FreeMemory {
  uint64_t bytes = 0;
  uint64_t promised = 0;

  uint64_t left() const { return bytes > promised ? bytes - promised : 0; }
};

class MemoryLedger {
 public:
  explicit MemoryLedger(std::unique_ptr<MemoryProbe> system);

  std::expected<FreeMemory, std::string> freeMemory(uint64_t coming_back = 0) const;
  std::expected<uint64_t, std::string> totalPhysicalBytes() const;

 private:
  friend class CaptureMemory;

  std::expected<FreeMemory, std::string> freeFor(const CaptureMemory* capture, uint64_t coming_back) const;

  std::unique_ptr<MemoryProbe> system_;
  mutable std::mutex mutex_;
  std::vector<const CaptureMemory*> captures_;
};

class CaptureMemory final : public MemoryProbe {
 public:
  CaptureMemory(std::shared_ptr<MemoryLedger> ledger, uint64_t promised_bytes);
  ~CaptureMemory() override;
  CaptureMemory(const CaptureMemory&) = delete;
  CaptureMemory& operator=(const CaptureMemory&) = delete;

  std::expected<uint64_t, std::string> freePhysicalBytes() override;
  std::expected<uint64_t, std::string> totalPhysicalBytes() override;
  std::string_view freeIsCalled() const override;

  void takes(std::shared_ptr<const ArenaMemory> arena);
  void ended();

 private:
  friend class MemoryLedger;

  uint64_t stillNeededBytes() const;

  std::shared_ptr<MemoryLedger> ledger_;
  uint64_t promised_bytes_;
  std::shared_ptr<const ArenaMemory> arena_;
  std::atomic<bool> beside_others_{false};
};

class MemoryBesideCaptures final : public MemoryProbe {
 public:
  explicit MemoryBesideCaptures(std::shared_ptr<const MemoryLedger> ledger, uint64_t coming_back = 0);

  std::expected<uint64_t, std::string> freePhysicalBytes() override;
  std::expected<uint64_t, std::string> totalPhysicalBytes() override;
  std::string_view freeIsCalled() const override;

 private:
  std::shared_ptr<const MemoryLedger> ledger_;
  uint64_t coming_back_;
  std::atomic<bool> beside_captures_{false};
};

}
