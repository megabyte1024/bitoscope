/*
 * SPDX-License-Identifier: MIT
 */

#include "itm_packets.h"

#include <algorithm>
#include <bitset>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint8_t kSyncEnd = 0x80;
constexpr uint32_t kSyncZeros = 5;
constexpr uint8_t kOverflow = 0x70;
constexpr uint8_t kGlobalTimeLow = 0x94;
constexpr uint8_t kGlobalTimeHigh = 0xB4;
constexpr uint8_t kFirstPortPage = 0x08;
constexpr uint8_t kGoesOn = 0x80;
constexpr size_t kLongestPacket = 7;

enum class HardwareSource : uint32_t { counters = 0, exception = 1, programCounter = 2 };
constexpr uint32_t kFirstWatchPlace = 8;
constexpr uint32_t kFirstWatchData = 16;
constexpr uint32_t kPastWatch = 24;

bool isSource(uint8_t header) { return (header & 3u) != 0; }
bool isHardware(uint8_t header) { return (header & 4u) != 0; }
bool isShortLocalTime(uint8_t header) { return (header & 0x8F) == 0 && header != 0; }
bool isLongLocalTime(uint8_t header) { return (header & 0xCF) == 0xC0; }

size_t payloadSize(uint8_t header) {
  constexpr size_t kSizes[4]{0, 1, 2, 4};
  return kSizes[header & 3u];
}

std::optional<size_t> lengthWhileItGoesOn(std::span<const TraceByte> bytes, size_t longest) {
  for (size_t i = 1; i < bytes.size(); ++i) {
    if (i + 1 == longest || (bytes[i].value & kGoesOn) == 0) return i + 1;
  }
  return std::nullopt;
}

std::optional<size_t> packetLength(std::span<const TraceByte> bytes) {
  const uint8_t header = bytes.front().value;
  if (isSource(header)) {
    const size_t length = 1 + payloadSize(header);
    return bytes.size() >= length ? std::optional(length) : std::nullopt;
  }
  if ((header & kGoesOn) == 0) return 1;
  return lengthWhileItGoesOn(bytes, header == kGlobalTimeHigh ? kLongestPacket : 5);
}

uint64_t littleEndian(std::span<const TraceByte> payload) {
  uint64_t value = 0;
  for (size_t i = 0; i < payload.size(); ++i) value |= uint64_t{payload[i].value} << (8 * i);
  return value;
}

uint64_t sevenBitGroups(std::span<const TraceByte> payload) {
  uint64_t value = 0;
  for (size_t i = 0; i < payload.size(); ++i) value |= uint64_t{payload[i].value & 0x7Fu} << (7 * i);
  return value;
}

void readException(ItmPacket& packet) {
  constexpr ItmKind kActions[4]{ItmKind::unknown, ItmKind::exceptionEntered, ItmKind::exceptionLeft,
                                ItmKind::exceptionResumed};
  packet.kind = kActions[(packet.value >> 12) & 3u];
  packet.value &= 0x1FF;
}

ItmKind kindOfProgramCounterSample(uint64_t value, size_t size) {
  constexpr uint64_t kAsleep = 0x00;
  constexpr uint64_t kHidden = 0xFF;
  if (size == 4) return ItmKind::programCounter;
  if (size == 1 && value == kAsleep) return ItmKind::asleep;
  if (size == 1 && value == kHidden) return ItmKind::programCounterHidden;
  return ItmKind::unknown;
}

ItmKind kindOfWatchPlace(bool address, uint64_t value, size_t size) {
  constexpr uint64_t kMatch = 0x01;
  if (address) return size >= 2 ? ItmKind::watchAddress : ItmKind::unknown;
  if (size == 4) return ItmKind::watchProgramCounter;
  return size == 1 && value == kMatch ? ItmKind::watchMatch : ItmKind::unknown;
}

void readHardwareSource(ItmPacket& packet, uint32_t source, size_t size) {
  if (source == static_cast<uint32_t>(HardwareSource::counters) && size == 1) {
    packet.kind = ItmKind::counters;
  } else if (source == static_cast<uint32_t>(HardwareSource::exception) && size == 2) {
    readException(packet);
  } else if (source == static_cast<uint32_t>(HardwareSource::programCounter)) {
    packet.kind = kindOfProgramCounterSample(packet.value, size);
  } else if (source >= kFirstWatchPlace && source < kPastWatch) {
    const bool second = (source & 1u) != 0;
    packet.portOrComparator = (source >> 1) & 3u;
    if (source >= kFirstWatchData) {
      packet.kind = second ? ItmKind::watchWrite : ItmKind::watchRead;
    } else {
      packet.kind = kindOfWatchPlace(second, packet.value, size);
    }
  }
}

ItmPacket readPacket(std::span<const TraceByte> bytes) {
  const uint8_t header = bytes.front().value;
  ItmPacket packet;
  packet.begin = bytes.front().begin;
  packet.end = bytes.back().end;
  packet.payload = bytes.subspan(1);
  if (isSource(header)) {
    packet.value = littleEndian(packet.payload);
    if (isHardware(header)) {
      readHardwareSource(packet, header >> 3, packet.payload.size());
    } else {
      packet.kind = ItmKind::stimulus;
      packet.portOrComparator = header >> 3;
    }
  } else if (header == kOverflow) {
    packet.kind = ItmKind::overflow;
  } else if (isShortLocalTime(header)) {
    packet.kind = ItmKind::localTime;
    packet.value = header >> 4;
  } else if (isLongLocalTime(header)) {
    const bool late = (header & 0x30) != 0;
    packet.kind = late ? ItmKind::localTimeLate : ItmKind::localTime;
    packet.value = sevenBitGroups(packet.payload);
  } else if (header == kGlobalTimeLow) {
    packet.kind = ItmKind::globalTimeLow;
    packet.value = sevenBitGroups(packet.payload) & 0x03FFFFFF;
  } else if (header == kGlobalTimeHigh) {
    packet.kind = ItmKind::globalTimeHigh;
    packet.value = sevenBitGroups(packet.payload);
  }
  if (packet.kind == ItmKind::unknown) {
    packet.value = header;
    packet.portOrComparator = 0;
  }
  return packet;
}

struct Reading {
  size_t packets = 0;
  uint32_t unknownPackets = 0;
  std::bitset<256> headers;
  std::bitset<256> unknownHeaders;
  bool wholePacketAtEnd = false;
};

Reading readFrom(std::span<const TraceByte> bytes) {
  Reading reading;
  while (!bytes.empty()) {
    const auto length = packetLength(bytes);
    if (!length) return reading;
    const uint8_t header = bytes.front().value;
    ++reading.packets;
    reading.headers.set(header);
    if (readPacket(bytes.first(*length)).kind == ItmKind::unknown) {
      ++reading.unknownPackets;
      reading.unknownHeaders.set(header);
    }
    bytes = bytes.subspan(*length);
  }
  reading.wholePacketAtEnd = true;
  return reading;
}

constexpr size_t kUnknownPacketFlaws = 8;

size_t flawsOf(const Reading& reading) {
  return reading.unknownPackets * kUnknownPacketFlaws + reading.headers.count();
}

uint32_t sumOfHeaders(const Reading& reading) {
  uint32_t sum = 0;
  for (uint32_t header = 0; header < reading.headers.size(); ++header) {
    if (reading.headers.test(header)) sum += header;
  }
  return sum;
}

}

ItmPlausibility itmPlausibility(std::span<const TraceByte> bytes) {
  ItmPlausibility best{0, SIZE_MAX};
  for (size_t first = 0; first < (std::min)(bytes.size(), kLongestPacket); ++first) {
    const Reading reading = readFrom(bytes.subspan(first));
    if (const size_t flaws = flawsOf(reading); flaws < best.flaws) best = {reading.packets, flaws};
  }
  return best;
}

void ItmPackets::byte(const TraceByte& byte) {
  if (byte.value == kSyncEnd && zeros_ >= kSyncZeros) {
    sync();
    return;
  }
  zeros_ = byte.value == 0 ? zeros_ + 1 : 0;
  if (state_ != State::reading) {
    open_.push(byte);
    if (state_ == State::searching && open_.size() == kBytesToFindHeaders) findHeaders(false);
    if (state_ == State::checking && open_.size() == kBytesToCheckHeader) checkHeader(false);
    return;
  }
  const bool zerosOpen = !open_.empty() && open_.front().value == 0;
  if (zerosOpen && byte.value == 0) {
    open_.front().end = byte.end;
    return;
  }
  if (zerosOpen) {
    publish(open_.all());
    open_.clear();
  }
  if (open_.empty() && isDoubtful(byte.value)) {
    open_.push(byte);
    state_ = State::checking;
    return;
  }
  if (open_.empty()) lengthOfOpen_ = isSource(byte.value) ? 1 + payloadSize(byte.value) : 0;
  open_.push(byte);
  const bool whole = lengthOfOpen_ != 0 ? open_.size() == lengthOfOpen_
                                        : open_.front().value != 0 && packetLength(open_.all()).has_value();
  if (!whole) return;
  publish(open_.all());
  open_.clear();
}

std::vector<TraceByte> ItmPackets::takeOpen() {
  const std::span<const TraceByte> all = open_.all();
  std::vector<TraceByte> bytes(all.begin(), all.end());
  open_.clear();
  return bytes;
}

void ItmPackets::sync() {
  size_t zerosOfPackets = zeros_ - kSyncZeros;
  if (state_ != State::reading) open_.shrinkTo(open_.size() - (std::min)(open_.size(), size_t{kSyncZeros}));
  while (state_ != State::reading && !open_.empty()) {
    if (decide(true)) continue;
    if (zerosOfPackets > 0) {
      --zerosOfPackets;
      open_.shrinkTo(open_.size() - 1);
    } else {
      decide(false);
    }
  }
  open_.clear();
  state_ = State::reading;
  zeros_ = 0;
}

bool ItmPackets::decide(bool packetEndsHere) {
  return state_ == State::searching ? findHeaders(packetEndsHere) : checkHeader(packetEndsHere);
}

void ItmPackets::pause() {
  if (state_ == State::searching && open_.empty()) state_ = State::reading;
  bool decided = true;
  while (state_ != State::reading && decided) decided = decide(true);
}

void ItmPackets::restart() {
  open_.clear();
  state_ = State::searching;
  zeros_ = 0;
  recentUses_.fill(0);
  headersNoted_ = 0;
}

void ItmPackets::finish() {
  while (state_ != State::reading && !open_.empty()) decide(false);
}

bool ItmPackets::findHeaders(bool packetEndsHere) {
  std::optional<std::tuple<size_t, uint32_t, size_t>> best;
  for (size_t first = 0; first < (std::min)(open_.size(), kLongestPacket); ++first) {
    const Reading reading = readFrom(open_.all().subspan(first));
    if (packetEndsHere && !reading.wholePacketAtEnd) continue;
    const std::tuple candidate{flawsOf(reading), sumOfHeaders(reading), first};
    if (!best || candidate < *best) best = candidate;
  }
  if (!best) return false;
  const std::vector<TraceByte> bytes = takeOpen();
  readAgain(std::span(bytes).subspan(std::get<2>(*best)));
  return true;
}

bool ItmPackets::checkHeader(bool packetEndsHere) {
  constexpr size_t kFlawsOfSkipping = kUnknownPacketFlaws;
  std::optional<std::pair<size_t, size_t>> best;
  for (size_t first = 0; first < (std::min)(open_.size(), kLongestPacket); ++first) {
    Reading reading = readFrom(open_.all().subspan(first));
    if (packetEndsHere && !reading.wholePacketAtEnd) {
      const bool restOfPacketMayFollow = first == 0;
      if (restOfPacketMayFollow) return false;
      continue;
    }
    for (uint32_t header = 0; header < recentUses_.size(); ++header) {
      if (recentUses_[header] > 0) reading.headers.reset(header);
    }
    const size_t flaws = reading.unknownHeaders.count() * kUnknownPacketFlaws + reading.headers.count();
    const std::pair candidate{flaws + (first > 0 ? kFlawsOfSkipping : 0), first};
    if (!best || candidate < *best) best = candidate;
  }
  if (!best) return false;
  const std::vector<TraceByte> bytes = takeOpen();
  const std::span<const TraceByte> all(bytes);
  const size_t skipped = best->second;
  if (skipped > 0) {
    ItmPacket unread;
    unread.value = all.front().value;
    unread.begin = all.front().begin;
    unread.end = all[skipped - 1].end;
    unread.payload = all.subspan(1, skipped - 1);
    sink_.packet(unread);
    readAgain(all.subspan(skipped));
    return true;
  }
  const auto length = packetLength(all);
  if (!length) {
    readOpenPacket(all);
    return true;
  }
  publish(all.first(*length));
  readAgain(all.subspan(*length));
  return true;
}

void ItmPackets::readAgain(std::span<const TraceByte> bytes) {
  state_ = State::reading;
  zeros_ = 0;
  for (const TraceByte& b : bytes) byte(b);
}

void ItmPackets::readOpenPacket(std::span<const TraceByte> bytes) {
  state_ = State::reading;
  zeros_ = 0;
  const uint8_t header = bytes.front().value;
  lengthOfOpen_ = isSource(header) ? 1 + payloadSize(header) : 0;
  for (const TraceByte& b : bytes) open_.push(b);
}

bool ItmPackets::isDoubtful(uint8_t header) const {
  constexpr size_t kHeadersToKnowStream = 64;
  return header != 0 && headersNoted_ >= kHeadersToKnowStream && recentUses_[header] == 0;
}

void ItmPackets::noteHeader(uint8_t header) {
  uint8_t& oldest = recentHeaders_[headersNoted_ % recentHeaders_.size()];
  if (headersNoted_ >= recentHeaders_.size()) --recentUses_[oldest];
  oldest = header;
  ++recentUses_[header];
  ++headersNoted_;
}

void ItmPackets::publish(std::span<const TraceByte> bytes) {
  const uint8_t header = bytes.front().value;
  noteHeader(header);
  if (header == kFirstPortPage) return;
  sink_.packet(readPacket(bytes));
}

}
