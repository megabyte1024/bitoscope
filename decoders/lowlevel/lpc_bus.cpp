/*
 * SPDX-License-Identifier: MIT
 */

#include "lpc_bus.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <span>

#include "native_lpc.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using L = NativeLpc;

constexpr uint8_t kStartTarget = 0x0;
constexpr uint8_t kStartMasterZero = 0x2;
constexpr uint8_t kStartMasterOne = 0x3;
constexpr uint8_t kStartTpm = 0x5;
constexpr uint8_t kStartFirmwareRead = 0xD;
constexpr uint8_t kStartFirmwareWrite = 0xE;
constexpr uint8_t kStartStop = 0xF;

constexpr uint8_t kReady = 0x0;
constexpr uint8_t kShortWait = 0x5;
constexpr uint8_t kLongWait = 0x6;
constexpr uint8_t kReadyMore = 0x9;
constexpr uint8_t kErrorSync = 0xA;
constexpr uint8_t kUndriven = 0xF;

constexpr uint32_t kAbortClocks = 4;
constexpr uint32_t kNoSyncClocks = 3;
constexpr uint32_t kBusMasterRequestChannel = 4;

constexpr uint32_t kIoType = 0;
constexpr uint32_t kMemoryType = 1;
constexpr uint32_t kDmaType = 2;

struct StartKind {
  uint8_t value;
  uint32_t cls;
};

constexpr std::array<StartKind, 7> kStarts{{{kStartTarget, L::kClassStart},
                                            {kStartMasterZero, L::kClassGrantZero},
                                            {kStartMasterOne, L::kClassGrantOne},
                                            {kStartTpm, L::kClassTpmStart},
                                            {kStartFirmwareRead, L::kClassFirmwareReadStart},
                                            {kStartFirmwareWrite, L::kClassFirmwareWriteStart},
                                            {kStartStop, L::kClassStop}}};

constexpr uint32_t cycleIndex(uint32_t cls) { return cls - L::kClassIoRead; }
constexpr bool isWrite(uint32_t cls) { return (cycleIndex(cls) & 1u) != 0; }
constexpr bool isFirmware(uint32_t cls) { return cls == L::kClassFirmwareRead || cls == L::kClassFirmwareWrite; }
constexpr bool isMaster(uint8_t start) { return start == kStartMasterZero || start == kStartMasterOne; }

struct FirmwareSize {
  uint32_t code;
  uint32_t bytes;
  bool writes;
};

constexpr std::array<FirmwareSize, 5> kFirmwareSizes{
    {{0, 1, true}, {1, 2, true}, {2, 4, true}, {4, 16, false}, {7, 128, false}}};

}

bool LpcBus::isDma() const { return cycle_.kind == L::kClassDmaRead || cycle_.kind == L::kClassDmaWrite; }

bool LpcBus::hostSendsDataFirst() const { return isDma() ? !isWrite(cycle_.kind) : isWrite(cycle_.kind); }

void LpcBus::emitFrom(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  out_.emit(begin, end, L::kRowFields, cls, value);
}

void LpcBus::error(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  out_.emit(begin, end, L::kRowErrors, cls, value);
}

void LpcBus::drop() {
  open_ = false;
  steps_.clear();
  next_ = 0;
  stepClocks_ = 0;
}

void LpcBus::advance(uint64_t position) {
  if (rested_ || !lastRise_ || position < *lastRise_ || position - *lastRise_ < restSamples_) return;
  rested_ = true;
  if (open_) error(lastBegin_, *lastRise_ + restSamples_, L::kClassCycleCut);
  low_ = {};
  drop();
}

uint64_t LpcBus::oldestOpen() const {
  uint64_t oldest = lastRise_ && !rested_ ? *lastRise_ + 1 : UINT64_MAX;
  if (open_) oldest = (std::min)(oldest, cycle_.begin);
  if (low_.clocks != 0) oldest = (std::min)(oldest, low_.begin);
  if (stepClocks_ != 0) oldest = (std::min)(oldest, stepBegin_);
  return oldest;
}

void LpcBus::clock(uint64_t at, bool frameHigh, uint8_t lad) {
  advance(at);
  const bool running = lastRise_ && !rested_;
  const uint64_t begin = running ? *lastRise_ + 1 : at;
  lastRise_ = at;
  lastBegin_ = begin;
  rested_ = false;
  if (!frameHigh) {
    if (low_.clocks == 0) low_.begin = begin;
    ++low_.clocks;
    low_.value = lad;
    return;
  }
  step(begin, at + 1, lad);
}

void LpcBus::frameRose(uint64_t at) {
  advance(at);
  if (low_.clocks != 0) startCycle(at + 1);
  low_ = {};
}

void LpcBus::startCycle(uint64_t end) {
  const uint8_t value = low_.value;
  const auto start = std::ranges::find(kStarts, value, &StartKind::value);
  const bool known = start != kStarts.end();
  const uint32_t cls = known ? start->cls : L::kClassReservedStart;
  emitFrom(low_.begin, end, cls, known ? 0 : value);
  if (!known) error(low_.begin, end, cls, value);
  if (value == kStartStop && low_.clocks >= kAbortClocks) {
    error(low_.begin, end, L::kClassAbort);
  } else if (open_) {
    error(low_.begin, end, L::kClassCycleCut);
  }
  drop();
  if (!known || value == kStartStop) return;
  open_ = true;
  cycle_ = {};
  cycle_.begin = low_.begin;
  cycle_.start = value;
  if (value == kStartFirmwareRead || value == kStartFirmwareWrite) {
    cycle_.kind = value == kStartFirmwareRead ? L::kClassFirmwareRead : L::kClassFirmwareWrite;
    expect(What::idsel);
    cycle_.addressNibbles = 7;
    expect(What::address, cycle_.addressNibbles);
    expect(What::firmwareSize);
    return;
  }
  if (isMaster(value)) expect(What::tar, 2);
  expect(What::type);
}

void LpcBus::step(uint64_t begin, uint64_t end, uint8_t lad) {
  if (next_ >= steps_.size()) return;
  const Step current = steps_[next_];
  if (stepClocks_ == 0) {
    stepBegin_ = begin;
    value_ = 0;
    waits_ = 0;
    undriven_ = 0;
    longWait_ = false;
  }
  if (current.what == What::sync) return syncClock(begin, end, lad);
  if (current.what == What::data) {
    value_ |= uint64_t{lad} << (4 * stepClocks_);
  } else {
    value_ = value_ << 4 | lad;
  }
  if (++stepClocks_ < current.clocks) return;
  stepClocks_ = 0;
  ++next_;
  finishStep(current, end);
}

void LpcBus::finishStep(const Step& done, uint64_t end) {
  const auto value = static_cast<uint32_t>(value_);
  switch (done.what) {
    case What::type: return typeRead(end);
    case What::idsel:
      cycle_.idsel = value;
      return emit(end, L::kClassIdsel, value);
    case What::address: {
      cycle_.address = value;
      const uint32_t nibbles = cycle_.addressNibbles;
      emit(end, nibbles == 4 ? L::kClassAddress16 : nibbles == 7 ? L::kClassAddress28 : L::kClassAddress32, value);
      if (isFirmware(cycle_.kind)) return;
      if (isMaster(cycle_.start)) return expect(What::size);
      return expectTransfer();
    }
    case What::channel: return channelRead(end);
    case What::size: {
      constexpr std::array<uint32_t, 4> kBytes{1, 2, 0, 4};
      return sizeRead(end, kBytes[value & 3u]);
    }
    case What::firmwareSize: {
      const auto size = std::ranges::find(kFirmwareSizes, value, &FirmwareSize::code);
      const bool usable = size != kFirmwareSizes.end() && (size->writes || !isWrite(cycle_.kind));
      return sizeRead(end, usable ? size->bytes : 0);
    }
    case What::tar: return emit(end, L::kClassTar);
    case What::data: return dataRead(end);
    case What::sync: return;
  }
}

void LpcBus::typeRead(uint64_t end) {
  const auto value = static_cast<uint32_t>(value_);
  const uint32_t type = value >> 2;
  const uint32_t write = (value >> 1) & 1u;
  const bool tpm = cycle_.start == kStartTpm;
  const bool master = isMaster(cycle_.start);
  const uint32_t highest = tpm ? kIoType : master ? kMemoryType : kDmaType;
  if (type > highest) return reserved(end, L::kClassReservedType, value);
  emit(end, L::kClassIoReadType + 2 * type + write);
  constexpr std::array<uint32_t, 3> kTargetKinds{L::kClassIoRead, L::kClassMemoryRead, L::kClassDmaRead};
  const uint32_t masterKind = type == kIoType ? L::kClassMasterIoRead : L::kClassMasterMemoryRead;
  cycle_.kind = (tpm ? L::kClassTpmRead : master ? masterKind : kTargetKinds[type]) + write;
  if (isDma()) return expect(What::channel);
  cycle_.addressNibbles = type == kIoType ? 4 : 8;
  expect(What::address, cycle_.addressNibbles);
}

void LpcBus::channelRead(uint64_t end) {
  const auto value = static_cast<uint32_t>(value_);
  cycle_.channel = value & 7u;
  cycle_.terminalCount = (value & 8u) != 0;
  if (cycle_.channel == kBusMasterRequestChannel) return reserved(end, L::kClassReservedChannel, cycle_.channel);
  emit(end, cycle_.terminalCount ? L::kClassLastChannel : L::kClassChannel, cycle_.channel);
  expect(What::size);
}

void LpcBus::sizeRead(uint64_t end, uint32_t bytes) {
  if (bytes == 0) return reserved(end, L::kClassReservedSize, value_);
  cycle_.bytes = bytes;
  emit(end, L::kClassSize, bytes);
  expectTransfer();
}

void LpcBus::expectTransfer() {
  if (isDma()) {
    if (hostSendsDataFirst()) expect(What::data, 2);
    expect(What::tar, 2);
    return expect(What::sync);
  }
  const bool first = hostSendsDataFirst();
  if (first) {
    for (uint32_t i = 0; i < cycle_.bytes; ++i) expect(What::data, 2);
  }
  expect(What::tar, 2);
  expect(What::sync);
  if (!first) {
    for (uint32_t i = 0; i < cycle_.bytes; ++i) expect(What::data, 2);
  }
  expect(What::tar, 2);
}

void LpcBus::syncClock(uint64_t begin, uint64_t end, uint8_t lad) {
  ++stepClocks_;
  if (lad == kShortWait || lad == kLongWait) {
    longWait_ = longWait_ || lad == kLongWait;
    undriven_ = 0;
    ++waits_;
    return;
  }
  if (lad == kUndriven) {
    ++waits_;
    if (++undriven_ < kNoSyncClocks) return;
    error(stepBegin_, end, L::kClassNoSync);
    tell(end, true);
    return drop();
  }
  const bool more = lad == kReadyMore && isDma();
  if (lad != kReady && lad != kErrorSync && !more) {
    stepBegin_ = begin;
    return reserved(end, L::kClassReservedSync, lad);
  }
  synced(begin, end, lad);
}

void LpcBus::synced(uint64_t begin, uint64_t end, uint8_t code) {
  const uint32_t cls = code == kReady ? L::kClassReady : code == kReadyMore ? L::kClassReadyMore : L::kClassErrorSync;
  emit(end, cls + (longWait_ ? 1 : 0), waits_);
  if (code == kErrorSync) {
    cycle_.errorSync = true;
    error(begin, end, L::kClassSyncError);
  }
  stepClocks_ = 0;
  ++next_;
  cycle_.more = code == kReadyMore;
  if (isDma()) {
    if (!hostSendsDataFirst()) return expect(What::data, 2);
    const bool last = !cycle_.more || cycle_.moved.size() == cycle_.bytes;
    if (last) tell(end);
    expect(What::tar, 2);
    if (last) return;
    expect(What::data, 2);
    expect(What::tar, 2);
    return expect(What::sync);
  }
  if (hostSendsDataFirst()) tell(end);
}

void LpcBus::dataRead(uint64_t end) {
  const auto byte = static_cast<uint8_t>(value_);
  emit(end, L::kClassData, byte);
  cycle_.moved.push_back(byte);
  constexpr uint32_t kPostPort = 0x80;
  if (cycle_.kind == L::kClassIoWrite && cycle_.address == kPostPort) {
    out_.emit(stepBegin_, end, L::kRowPost, L::kClassPostCode, byte);
  }
  if (hostSendsDataFirst()) return;
  if (isDma()) {
    if (cycle_.more && cycle_.moved.size() < cycle_.bytes) return expect(What::sync);
    tell(end);
    return expect(What::tar, 2);
  }
  if (cycle_.moved.size() == cycle_.bytes) tell(end);
}

void LpcBus::reserved(uint64_t end, uint32_t cls, uint64_t value) {
  emit(end, cls, value);
  error(stepBegin_, end, cls, value);
  drop();
}

std::string LpcBus::cycleText(bool noSync) const {
  std::string text;
  if (isDma()) {
    text = std::format("channel {}{}", cycle_.channel, cycle_.terminalCount ? ", terminal count" : "");
  } else {
    if (isMaster(cycle_.start)) text = std::format("master {}, ", cycle_.start - kStartMasterZero);
    if (isFirmware(cycle_.kind)) text = std::format("IDSEL {:X}, ", cycle_.idsel);
    std::format_to(std::back_inserter(text), "0x{:0{}X}", cycle_.address, cycle_.addressNibbles);
  }
  if (!cycle_.moved.empty()) text += " =";
  for (const uint8_t byte : cycle_.moved) std::format_to(std::back_inserter(text), " {:02X}", byte);
  if (cycle_.errorSync) text += ", SYNC error";
  if (noSync) text += ", no SYNC";
  return text;
}

void LpcBus::tell(uint64_t end, bool noSync) {
  if (!open_) return;
  open_ = false;
  const std::string text = cycleText(noSync);
  out_.emitBytes(cycle_.begin, end, L::kRowCycles, cycle_.kind,
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
