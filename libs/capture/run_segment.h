/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace bitoscope::capture {

inline constexpr uint8_t kRunTagZero = 0x00;
inline constexpr uint8_t kRunTagOne = 0xFF;
inline constexpr uint8_t kRunTagLiteral = 0x01;
inline constexpr uint8_t kRunTagRepeat = 0x02;

std::optional<size_t> encodeRunSegment(std::span<const uint8_t> canonical, std::span<uint8_t> stored);

std::expected<void, std::string> decodeRunSegment(std::span<const uint8_t> stored, std::span<uint8_t> canonical);

struct RunSegmentSplit {
  std::vector<uint8_t> head;
  std::vector<uint8_t> tail;
};

std::expected<RunSegmentSplit, std::string> splitRunSegment(std::span<const uint8_t> stored, uint64_t head_bytes);

std::expected<uint64_t, std::string> measureRunSegment(std::span<const uint8_t> stored);

struct RunToken {
  bool literal = false;
  uint8_t value = 0;
  uint64_t count = 0;
  std::span<const uint8_t> bytes;
};

std::expected<size_t, std::string> readRunToken(std::span<const uint8_t> stored, size_t at, RunToken& token);

struct RunSegmentCursor {
  size_t token = 0;
  uint64_t taken = 0;
};

std::expected<void, std::string> takeRunSegmentHead(std::span<const uint8_t> stored, RunSegmentCursor& cursor,
                                                   uint64_t head_bytes, std::vector<uint8_t>& head);

}
