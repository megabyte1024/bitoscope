/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "zstd_block.h"

namespace bitoscope::capture {

size_t pulseRoomBytes(size_t canonical_bytes);

std::optional<size_t> writePulses(std::span<const uint8_t> canonical, std::span<uint8_t> room);

std::expected<std::optional<size_t>, std::string> writePulsesOfRuns(std::span<const uint8_t> runs,
                                                                    size_t canonical_bytes, std::span<uint8_t> room);

std::expected<void, std::string> readPulses(std::span<const uint8_t> pulses, std::span<uint8_t> canonical);

class PulseSegmentPacker {
 public:
  PulseSegmentPacker() = default;

  static uint64_t memoryBytes(size_t max_canonical_bytes);
  static std::expected<PulseSegmentPacker, std::string> create(size_t max_canonical_bytes);

  std::expected<std::optional<size_t>, std::string> packIfFits(std::span<const uint8_t> canonical,
                                                               std::span<uint8_t> dst);

  std::expected<std::optional<size_t>, std::string> packRunsIfFits(std::span<const uint8_t> runs,
                                                                   size_t canonical_bytes, std::span<uint8_t> dst);

 private:
  std::unique_ptr<uint8_t[]> pulses_;
  size_t pulses_bytes_ = 0;
  bitoscope::host::ZstdPacker zstd_;
};

std::expected<void, std::string> decodePulseSegment(std::span<const uint8_t> stored, std::span<uint8_t> canonical);

}
