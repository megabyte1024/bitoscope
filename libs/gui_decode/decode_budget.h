/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "annotation_memory.h"
#include "decoder.h"
#include "result_budget.h"

namespace bitoscope::capture {
class MemoryLedger;
}

namespace bitoscope::gui_decode {

class MemoryShare;

class LockedMemory {
 public:
  explicit LockedMemory(std::shared_ptr<bitoscope::annotation_groups::AnnotationMemory> counter);
  std::uint64_t sharedBytes();
  void mayStillTake(std::uint64_t bytes);
  std::uint64_t limitWithin(std::uint64_t budgetBytes);

 private:
  friend class MemoryShare;
  std::uint64_t sharedBytesLocked() const;
  bool acquireLocked(std::size_t bytes);
  void releaseLocked(std::uint64_t bytes);

  std::mutex mutex_;
  std::optional<std::uint64_t> left_;
  std::uint64_t loweredTo_ = 0;
  std::shared_ptr<bitoscope::annotation_groups::AnnotationMemory> counter_;
  std::vector<MemoryShare*> shares_;
};

class MemoryShare final : public bitoscope::annotation_groups::AnnotationMemory {
 public:
  enum class Kind { Result, Snapshot };
  explicit MemoryShare(LockedMemory& memory, Kind kind = Kind::Result);
  ~MemoryShare() override;
  MemoryShare(const MemoryShare&) = delete;
  MemoryShare& operator=(const MemoryShare&) = delete;
  bool acquire(std::size_t bytes) override;
  void release(std::size_t bytes) override;
  void giveBack();

 private:
  friend class LockedMemory;
  void giveBackLocked();

  LockedMemory& memory_;
  Kind kind_;
  std::uint64_t held_ = 0;
  bool refused_ = false;
};

using annotation_groups::budgetMibFromEnvironment;
using annotation_groups::decoderBudgetBytes;
using annotation_groups::kBudgetEnvironmentVariable;
using annotation_groups::kMaximumBudgetMib;
using annotation_groups::kMiB;
using annotation_groups::kMinimumAutomaticBudgetBytes;
using annotation_groups::parseBudgetMib;

std::expected<std::uint64_t, std::string> liveDecoderBudgetBytes(std::optional<std::uint64_t> environmentMib,
                                                                 std::uint64_t preferenceMib, std::uint64_t freeBytes,
                                                                 std::uint64_t capturesStillNeed);

std::expected<std::uint64_t, std::string> liveRunBudget(const bitoscope::capture::MemoryLedger& ledger,
                                                        std::optional<std::uint64_t> environmentMib,
                                                        std::uint64_t preferenceMib, std::uint64_t comingBackBytes = 0);

std::uint64_t roomBesideCaptures(const bitoscope::capture::MemoryLedger& ledger, std::uint64_t comingBackBytes = 0);

std::uint64_t endedCaptureRunBudget(const bitoscope::capture::MemoryLedger& ledger,
                                    std::optional<std::uint64_t> environmentMib, std::uint64_t preferenceMib,
                                    std::uint64_t comingBackBytes = 0);

std::string decodedResultsMayHoldText(std::uint64_t budgetBytes);

std::string budgetFailureText(const bitoscope::decode::Decoder& decoder,
                              const bitoscope::annotation_groups::GroupsRefusal& refusal, std::uint64_t budgetBytes);

}
