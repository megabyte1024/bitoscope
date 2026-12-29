/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

namespace bitoscope::acquisition {

inline constexpr uint64_t kRingSlotMiB = 4;
inline constexpr uint64_t kDefaultRingMiB = 256;
inline constexpr uint32_t kMinRingSlots = 2;
inline constexpr uint64_t kSmallestSlotBytes = uint64_t{64} * 1024;
inline constexpr uint64_t kSlotStepBytes = 4096;
inline constexpr uint32_t kMaxPackWorkers = 1024;
inline constexpr uint32_t kMinPackWorkers = 2;
inline constexpr uint64_t kPackWorkerBytesPerSecond = 200'000'000;

struct RingGeometry {
  uint32_t slot_count = 0;
  uint64_t slot_payload_bytes = 0;

  bool operator==(const RingGeometry&) const = default;
};

std::expected<RingGeometry, std::string> ringGeometryForMiB(uint64_t mib);

RingGeometry ringShrunkTo(const RingGeometry& asked, uint64_t payload_bytes);

uint64_t ringBytesThatHold(uint64_t samples);

uint64_t samplesInDriversPatience(uint64_t sample_rate_milli_hz);

std::expected<uint64_t, std::string> ringMappingBytes(const RingGeometry& geometry);

std::expected<uint64_t, std::string> acquisitionHeldBackBytes(uint64_t capture_held_back,
                                                              const std::optional<RingGeometry>& ring);

uint64_t captureBytesPerSecond(uint32_t channels, uint64_t sample_rate_milli_hz);

uint32_t defaultPackWorkers(uint32_t hardware_threads, uint64_t bytes_per_second);
uint32_t defaultClearingWorkers(uint32_t hardware_threads);

}
