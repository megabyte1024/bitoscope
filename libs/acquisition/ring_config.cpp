/*
 * SPDX-License-Identifier: MIT
 */

#include "ring_config.h"

#include <algorithm>
#include <format>
#include <limits>

#include "bulk_ring.h"
#include "mul_div.h"

namespace bitoscope::acquisition {

namespace {

constexpr uint64_t kMiB = uint64_t{1024} * 1024;

}

std::expected<RingGeometry, std::string> ringGeometryForMiB(uint64_t mib) {
  if (mib % kRingSlotMiB != 0) {
    return std::unexpected(std::format("ring is made of {} MiB slots, so its size must be multiple of {} MiB; {} is "
                                       "not", kRingSlotMiB, kRingSlotMiB, mib));
  }
  const uint64_t slots = mib / kRingSlotMiB;
  if (slots < kMinRingSlots) {
    return std::unexpected(std::format("ring needs at least {} slots of {} MiB ({} MiB); {} MiB is {}", kMinRingSlots,
                                       kRingSlotMiB, kMinRingSlots * kRingSlotMiB, mib, slots));
  }
  if (slots > std::numeric_limits<uint32_t>::max()) {
    return std::unexpected(std::format("{} MiB is {} slots, more than ring can count ({})", mib, slots,
                                       std::numeric_limits<uint32_t>::max()));
  }
  return RingGeometry{static_cast<uint32_t>(slots), kRingSlotMiB * kMiB};
}

RingGeometry ringShrunkTo(const RingGeometry& asked, uint64_t payload_bytes) {
  if (asked.slot_count == 0) return asked;
  const uint64_t steps = payload_bytes / asked.slot_count / kSlotStepBytes + 1;
  const uint64_t slot = steps > asked.slot_payload_bytes / kSlotStepBytes ? asked.slot_payload_bytes : steps * kSlotStepBytes;
  return {asked.slot_count, (std::max)(slot, (std::min)(asked.slot_payload_bytes, kSmallestSlotBytes))};
}

uint64_t ringBytesThatHold(uint64_t samples) {
  constexpr uint64_t kBytesPerSampleOfWidestDevice = 4;
  constexpr uint64_t kMostSlotsPerFullOne = 2;
  constexpr uint64_t kFactor = kBytesPerSampleOfWidestDevice * kMostSlotsPerFullOne;
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  return samples > kMax / kFactor ? kMax : samples * kFactor;
}

uint64_t samplesInDriversPatience(uint64_t sample_rate_milli_hz) {
  constexpr uint64_t kMilliHzMsPerSample = 1'000'000;
  return fixed_math::mulDivFloor(sample_rate_milli_hz, bitoscope::bulk_ring::kDefaultStaleAfterMs, kMilliHzMsPerSample);
}

std::expected<uint64_t, std::string> ringMappingBytes(const RingGeometry& geometry) {
  namespace layout = bitoscope::bulk_ring::layout;
  if (geometry.slot_count == 0 || geometry.slot_payload_bytes == 0) {
    return std::unexpected(std::string("ring needs at least one slot of at least one byte"));
  }
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  if (geometry.slot_payload_bytes > kMax - bitoscope::bulk_ring::kPayloadAlignment - layout::kSlotFixedBytes) {
    return std::unexpected(std::format("slot of {} bytes does not fit in 64 bits", geometry.slot_payload_bytes));
  }
  const uint64_t stride = layout::slotStride(geometry.slot_payload_bytes);
  if (stride > (kMax - sizeof(layout::ControlBlock)) / geometry.slot_count) {
    return std::unexpected(std::format("{} slots of {} bytes do not fit in 64 bits", geometry.slot_count,
                                       geometry.slot_payload_bytes));
  }
  return layout::slotOffset(geometry.slot_payload_bytes, geometry.slot_count);
}

std::expected<uint64_t, std::string> acquisitionHeldBackBytes(
    uint64_t capture_held_back, const std::optional<RingGeometry>& ring) {
  if (!ring) return capture_held_back;
  auto ring_bytes = ringMappingBytes(*ring);
  if (!ring_bytes) return std::unexpected(std::format("cannot size bulk ring: {}", ring_bytes.error()));
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  return capture_held_back > kMax - *ring_bytes ? kMax : capture_held_back + *ring_bytes;
}

uint64_t captureBytesPerSecond(uint32_t channels, uint64_t sample_rate_milli_hz) {
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  constexpr uint64_t kMilliHzBitsPerByte = 8000;
  if (channels != 0 && sample_rate_milli_hz > kMax / channels) return kMax;
  return uint64_t{channels} * sample_rate_milli_hz / kMilliHzBitsPerByte;
}

uint32_t defaultPackWorkers(uint32_t hardware_threads, uint64_t bytes_per_second) {
  const uint32_t machine = defaultClearingWorkers(hardware_threads);
  const uint64_t per_rate = bytes_per_second / kPackWorkerBytesPerSecond +
                            (bytes_per_second % kPackWorkerBytesPerSecond != 0 ? 1 : 0) + 1;
  const uint64_t wanted = (std::max)(per_rate, uint64_t{kMinPackWorkers});
  return static_cast<uint32_t>((std::min)(wanted, uint64_t{machine}));
}

uint32_t defaultClearingWorkers(uint32_t hardware_threads) { return hardware_threads > 3 ? hardware_threads - 2 : 1; }

}
