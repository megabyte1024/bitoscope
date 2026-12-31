/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <utility>

#include "attached_ring.h"
#include "ring_layout.h"
#include "ring_waits.h"

namespace bitoscope::bulk_ring {

struct FailedRecord {
  uint64_t at_sample = 0;
  uint64_t lost_samples = 0;
  std::string reason;
  FailureKind kind = FailureKind::Unspecified;

  bool operator==(const FailedRecord&) const = default;
};

struct ReadChunk {
  ChunkHeader header;
  std::span<const uint8_t> payload;
};

enum class PollStatus {
  Chunk,
  Empty,
  Ended,
  Failed,
  Invalid,
};

struct Poll {
  PollStatus status = PollStatus::Empty;
  ReadChunk chunk;
  std::string error;
};

class RingConsumer final : public AttachedRing {
 public:
  explicit RingConsumer(AttachedRing ring) : AttachedRing(std::move(ring)) {}
  RingConsumer(RingConsumer&&) noexcept = default;
  ~RingConsumer();

  size_t mappingBytes() const { return mapping().bytes(); }

  FailedRecord failedRecord() const;

  Poll peek();

  Poll wait(uint64_t deadline_ms);

  std::expected<void, std::string> release();

  std::expected<void, std::string> advance();

  std::expected<void, std::string> releaseSlotsBefore(uint64_t slot);

  uint64_t readingSlot() const;
  uint64_t retainedSlots() const { return reading_.ahead; }

  void close();

  void heartbeat();

 private:
  friend struct RingTestAccess;

  void blockUntilWoken(uint64_t timeout_ms);
  void wakeProducer();

  struct Reading {
    uint64_t ahead = 0;
    uint32_t chunks = 0;
    uint64_t offset = 0;
    bool peeked = false;
    uint64_t peeked_end = 0;
    bool peeked_last = false;
  };
  Reading reading_;
  WaitCounters waits_;
};

}
