/*
 * SPDX-License-Identifier: MIT
 */

#include "ring_creation.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <random>
#include <utility>

#include "ring_objects_creation.h"
#include "ring_text.h"
#include "ring_words.h"

namespace bitoscope::bulk_ring {

namespace {

uint64_t mix64(uint64_t x) {
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

std::expected<AttachedRing, std::string> createRing(std::string_view name, const RingSize& size, uint64_t capture_id,
                                                    Timing timing, uint32_t flush_after_ms) {
  if (auto ok = checkRingName(name); !ok) {
    return std::unexpected(ok.error());
  }
  const auto bytes = mappingBytesFor(size);
  if (!bytes) {
    return std::unexpected(std::format("cannot create ring {}: {}", inQuotes(name), bytes.error()));
  }
  auto mapping = createSharedMapping(name, *bytes);
  if (!mapping) {
    return std::unexpected(std::move(mapping.error()));
  }
  auto consumer_wake = createWakeObject(name, wakeObjectName(name));
  if (!consumer_wake) {
    return std::unexpected(std::move(consumer_wake.error()));
  }
  auto producer_wake = createWakeObject(name, producerWakeObjectName(name));
  if (!producer_wake) {
    return std::unexpected(std::move(producer_wake.error()));
  }
  layout::ControlBlock& c = *reinterpret_cast<layout::ControlBlock*>(mapping->base());
  std::memset(&c, 0, sizeof(c));
  c.info.layout_version = kLayoutVersion;
  c.info.slot_count = size.slot_count;
  c.info.slot_payload_bytes = size.slot_payload_bytes;
  c.info.capture_id = capture_id;
  c.info.flush_after_ms = flush_after_ms;
  storeRelease(c.producer.producer_state, static_cast<uint32_t>(ProducerState::Attached));
  storeRelease(c.consumer.consumer_state, static_cast<uint32_t>(ConsumerState::Reading));
  storeRelease(c.consumer.consumer_heartbeat_ms, timing.now());
  storeRelease(c.info.magic, kMagic);
  return AttachedRing(std::string(name), std::move(*mapping), std::move(*consumer_wake), std::move(*producer_wake), size,
                      capture_id, flush_after_ms, std::move(timing));
}

}

std::string makeRingName() {
  uint64_t random = 0;
  try {
    std::random_device device;
    random = (uint64_t{device()} << 32) ^ uint64_t{device()};
  } catch (...) {
  }
  return makeRingNameFrom(random);
}

std::string makeRingNameFrom(uint64_t random) {
  static std::atomic<uint64_t> counter{0};
  const auto ticks = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
  const uint64_t differs_without_random =
      mix64(ticks + 0x9E3779B97F4A7C15ull * (counter.fetch_add(1, std::memory_order_relaxed) + 1));
  return std::format("bts-{:016x}", random ^ differs_without_random);
}

std::expected<RingConsumer, std::string> createRingToRead(std::string_view name, const RingSize& size,
                                                          uint64_t capture_id, Timing timing, uint32_t flush_after_ms) {
  return createRing(name, size, capture_id, std::move(timing), flush_after_ms).transform([](AttachedRing&& ring) {
    return RingConsumer(std::move(ring));
  });
}

std::expected<RingProducer, std::string> createRingToWrite(std::string_view name, const RingSize& size,
                                                           uint64_t capture_id, Timing timing, uint32_t flush_after_ms) {
  return createRing(name, size, capture_id, std::move(timing), flush_after_ms).transform([](AttachedRing&& ring) {
    return RingProducer(std::move(ring));
  });
}

}
