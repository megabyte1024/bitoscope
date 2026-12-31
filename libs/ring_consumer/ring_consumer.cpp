/*
 * SPDX-License-Identifier: MIT
 */

#include "ring_consumer.h"

#include <algorithm>
#include <format>
#include <utility>

#include "numbers_as_text.h"
#include "ring_text.h"
#include "ring_words.h"

namespace bitoscope::bulk_ring {

using display_text::withThousands;

namespace {

struct ProducerSeen {
  uint32_t state;
  uint64_t produced;
};

ProducerSeen stateAndThenAllProducedUpToIt(layout::ControlBlock& c) {
  const uint32_t state = loadAcquire(c.producer.producer_state);
  return {state, loadAcquire(c.producer.produced)};
}

}

RingConsumer::~RingConsumer() {
  const bool movedFrom = mapping().base() == nullptr;
  if (!movedFrom) close();
}

FailedRecord RingConsumer::failedRecord() const {
  layout::ProducerLine& p = control().producer;
  if (loadAcquire(p.producer_state) != static_cast<uint32_t>(ProducerState::Failed)) {
    return {};
  }
  const char* reason = p.reason;
  const char* reason_end = std::find(reason, reason + kReasonBytes, '\0');
  return FailedRecord{p.failed_at_sample, p.lost_samples, std::string(reason, reason_end),
                      static_cast<FailureKind>(p.failure_kind)};
}

Poll RingConsumer::peek() {
  layout::ControlBlock& c = control();
  const auto [state, produced] = stateAndThenAllProducedUpToIt(c);
  const uint64_t consumed = loadRelaxed(c.consumer.consumed);

  Poll poll;
  const auto invalid = [&poll, this](std::string what) {
    poll.status = PollStatus::Invalid;
    poll.error = std::format("ring {}: {}", inQuotes(name()), std::move(what));
    return poll;
  };
  if (produced < consumed) {
    return invalid(std::format("producer's count {} is behind consumer's {}", produced, consumed));
  }
  if (produced - consumed > slotCount()) {
    return invalid(std::format("producer's count {} is more than ring's {} slots ahead of consumer's {}", produced,
                               withThousands(slotCount()), consumed));
  }
  const uint64_t reading = consumed + reading_.ahead;
  if (produced != reading) {
    const layout::SlotHeader copy = slotHeader(reading);
    const uint32_t chunk_count = copy.chunk_count;
    const uint64_t used_bytes = copy.used_bytes;
    const std::string which = std::format("slot {}", reading);
    if (chunk_count == 0 || chunk_count > layout::kMaxChunksPerSlot) {
      return invalid(std::format("{} was committed with {} chunks; slot holds 1 to {}", which, chunk_count,
                                 layout::kMaxChunksPerSlot));
    }
    if (used_bytes > layout::chunkAreaBytes(slotPayloadBytes())) {
      return invalid(std::format("{} says its chunks take {} bytes, but slot holds {}", which,
                                 withThousands(used_bytes),
                                 withThousands(layout::chunkAreaBytes(slotPayloadBytes()))));
    }
    if (reading_.chunks >= chunk_count) {
      return invalid(std::format("{} says it holds {} chunks, but {} of them have been read", which, chunk_count,
                                 reading_.chunks));
    }
    const uint64_t at = reading_.offset;
    if (at + sizeof(layout::ChunkRecord) > used_bytes) {
      return invalid(std::format("chunk {} of {} starts past {} bytes its chunks take", reading_.chunks, which,
                                 withThousands(used_bytes)));
    }
    const layout::ChunkRecord& record = *reinterpret_cast<const layout::ChunkRecord*>(chunkArea(reading) + at);
    const ChunkHeader header{record.first_sample_index, record.num_samples, record.num_channels,
                             record.encoding,           record.sample_rate_milli_hz, record.capture_id,
                             record.payload_bytes};
    if (header.payload_bytes > slotPayloadBytes()) {
      return invalid(std::format("chunk {} of {} claims payload of {} bytes, but chunk carries at most {}",
                                 reading_.chunks, which, withThousands(header.payload_bytes),
                                 withThousands(slotPayloadBytes())));
    }
    const uint64_t end = at + layout::chunkBytes(header.payload_bytes);
    const bool last = reading_.chunks + 1 == chunk_count;
    if (end > used_bytes || (last && end != used_bytes)) {
      return invalid(std::format("{}'s chunk {} of {} ends at byte {}, but slot says its chunks take {}", which,
                                 reading_.chunks, chunk_count, end, withThousands(used_bytes)));
    }
    poll.status = PollStatus::Chunk;
    poll.chunk.header = header;
    poll.chunk.payload = std::span<const uint8_t>(chunkArea(reading) + at + sizeof(layout::ChunkRecord),
                                                  static_cast<size_t>(header.payload_bytes));
    reading_.peeked = true;
    reading_.peeked_end = end;
    reading_.peeked_last = last;
    return poll;
  }
  switch (static_cast<ProducerState>(state)) {
    case ProducerState::Attached:
      poll.status = PollStatus::Empty;
      return poll;
    case ProducerState::Ended:
      poll.status = PollStatus::Ended;
      return poll;
    case ProducerState::Failed:
      poll.status = PollStatus::Failed;
      return poll;
  }
  return invalid(std::format("producer state {} is not one this build knows", state));
}

Poll RingConsumer::wait(uint64_t deadline_ms) {
  Backoff backoff;
  for (;;) {
    Poll poll = peek();
    if (poll.status != PollStatus::Empty) {
      return poll;
    }
    heartbeat();
    const uint64_t now = nowMs();
    if (now >= deadline_ms) {
      return poll;
    }
    if (!backoff.spin()) {
      blockUntilWoken((std::min)(deadline_ms - now, kMaxWakeWaitMs));
    }
  }
}

void RingConsumer::blockUntilWoken(uint64_t timeout_ms) {
  layout::ControlBlock& c = control();
  const auto idle = [&] {
    return loadSeqCst(c.producer.produced) == loadRelaxed(c.consumer.consumed) + reading_.ahead &&
           loadSeqCst(c.producer.producer_state) == static_cast<uint32_t>(ProducerState::Attached);
  };
  waitWhile(idle, c.consumer.consumer_waiting, consumerWake(), timeout_ms, waits_);
}

std::expected<void, std::string> RingConsumer::release() {
  if (!reading_.peeked) {
    return std::unexpected(std::format("release on ring {} without chunk from peek()", inQuotes(name())));
  }
  reading_.peeked = false;
  reading_.chunks += 1;
  reading_.offset = reading_.peeked_end;
  if (reading_.peeked_last) {
    layout::ControlBlock& c = control();
    const uint64_t consumed = loadRelaxed(c.consumer.consumed);
    reading_.chunks = 0;
    reading_.offset = 0;
    storeSeqCst(c.consumer.consumed, consumed + reading_.ahead + 1);
    reading_.ahead = 0;
    wakeProducer();
  } else if (reading_.ahead != 0) {
    layout::ControlBlock& c = control();
    storeSeqCst(c.consumer.consumed, loadRelaxed(c.consumer.consumed) + reading_.ahead);
    reading_.ahead = 0;
    wakeProducer();
  }
  return {};
}

void RingConsumer::wakeProducer() {
  if (loadSeqCst(control().producer.producer_waiting) != 0) {
    producerWake().signal();
  }
}

std::expected<void, std::string> RingConsumer::advance() {
  if (!reading_.peeked) {
    return std::unexpected(std::format("advance on ring {} without chunk from peek()", inQuotes(name())));
  }
  reading_.peeked = false;
  reading_.chunks += 1;
  reading_.offset = reading_.peeked_end;
  if (reading_.peeked_last) {
    reading_.chunks = 0;
    reading_.offset = 0;
    reading_.ahead += 1;
  }
  return {};
}

std::expected<void, std::string> RingConsumer::releaseSlotsBefore(uint64_t slot) {
  layout::ControlBlock& c = control();
  const uint64_t consumed = loadRelaxed(c.consumer.consumed);
  if (slot <= consumed) {
    return {};
  }
  if (slot - consumed > reading_.ahead) {
    return std::unexpected(std::format("ring {}: cannot hand back slots before slot {}: slot {} and ones before it "
                                       "have not been read past (consumer reads slot {})", inQuotes(name()), slot, slot,
                                       consumed + reading_.ahead));
  }
  reading_.ahead -= slot - consumed;
  storeSeqCst(c.consumer.consumed, slot);
  wakeProducer();
  return {};
}

uint64_t RingConsumer::readingSlot() const { return loadRelaxed(control().consumer.consumed) + reading_.ahead; }

void RingConsumer::close() {
  storeSeqCst(control().consumer.consumer_state, static_cast<uint32_t>(ConsumerState::Closed));
  wakeProducer();
}

void RingConsumer::heartbeat() { storeRelease(control().consumer.consumer_heartbeat_ms, nowMs()); }

}
