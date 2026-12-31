/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "attached_ring.h"
#include "ring_consumer.h"
#include "ring_producer.h"

namespace bitoscope::bulk_ring {

inline constexpr uint32_t kDefaultFlushAfterMs = 8;

std::string makeRingName();
std::string makeRingNameFrom(uint64_t random);

std::expected<RingConsumer, std::string> createRingToRead(std::string_view name, const RingSize& size,
                                                          uint64_t capture_id, Timing timing = {},
                                                          uint32_t flush_after_ms = kDefaultFlushAfterMs);

std::expected<RingProducer, std::string> createRingToWrite(std::string_view name, const RingSize& size,
                                                           uint64_t capture_id, Timing timing = {},
                                                           uint32_t flush_after_ms = kDefaultFlushAfterMs);

}
