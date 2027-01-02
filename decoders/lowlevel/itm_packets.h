/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "trace_byte.h"

namespace bitoscope::decoders_lowlevel {

enum class ItmKind {
  stimulus,
  overflow,
  localTime,
  localTimeLate,
  globalTimeLow,
  globalTimeHigh,
  counters,
  exceptionEntered,
  exceptionLeft,
  exceptionResumed,
  programCounter,
  programCounterHidden,
  asleep,
  watchProgramCounter,
  watchAddress,
  watchRead,
  watchWrite,
  watchMatch,
  unknown,
};

struct ItmPacket {
  ItmKind kind = ItmKind::unknown;
  uint32_t portOrComparator = 0;
  uint64_t value = 0;
  uint64_t begin = 0;
  uint64_t end = 0;
  std::span<const TraceByte> payload{};
};

struct ItmPlausibility {
  size_t packets = 0;
  size_t flaws = 0;
};

ItmPlausibility itmPlausibility(std::span<const TraceByte> bytes);

class OpenBytes {
 public:
  static constexpr size_t kRoom = 256;

  void push(const TraceByte& byte) { bytes_[size_++] = byte; }
  void shrinkTo(size_t size) { size_ = size; }
  void clear() { size_ = 0; }
  size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  TraceByte& front() { return bytes_.front(); }
  std::span<const TraceByte> all() const { return std::span(bytes_).first(size_); }

 private:
  std::array<TraceByte, kRoom> bytes_{};
  size_t size_ = 0;
};

class ItmSink {
 public:
  virtual ~ItmSink() = default;
  virtual void packet(const ItmPacket& packet) = 0;
};

class ItmPackets {
 public:
  static constexpr size_t kBytesToFindHeaders = OpenBytes::kRoom;
  static constexpr size_t kBytesToCheckHeader = 64;

  explicit ItmPackets(ItmSink& sink) : sink_(sink) {}

  void byte(const TraceByte& byte);
  void pause();
  void restart();
  void finish();

  bool isSearching() const { return state_ == State::searching; }
  uint64_t oldestOpen() const { return open_.empty() ? UINT64_MAX : open_.all().front().begin; }

 private:
  enum class State { searching, reading, checking };

  bool decide(bool packetEndsHere);
  bool findHeaders(bool packetEndsHere);
  bool checkHeader(bool packetEndsHere);
  void sync();
  bool isDoubtful(uint8_t header) const;
  void noteHeader(uint8_t header);
  void readAgain(std::span<const TraceByte> bytes);
  void readOpenPacket(std::span<const TraceByte> bytes);
  std::vector<TraceByte> takeOpen();
  void publish(std::span<const TraceByte> packet);

  ItmSink& sink_;
  OpenBytes open_;
  size_t lengthOfOpen_ = 0;
  State state_ = State::searching;
  uint32_t zeros_ = 0;

  std::array<uint8_t, 256> recentHeaders_{};
  std::array<uint32_t, 256> recentUses_{};
  size_t headersNoted_ = 0;
};

}
