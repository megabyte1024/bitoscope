/*
 * SPDX-License-Identifier: MIT
 */

#include "sd_bus_data.h"

#include <format>
#include <iterator>
#include <span>
#include <string>

#include "native_sd_bus.h"
#include "numbers_as_text.h"
#include "sd_bus_tokens.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kCrcBits = 16;
constexpr uint32_t kStatusClocks = 8;
constexpr uint32_t kStatusBits = 3;
constexpr uint32_t kPositiveStatus = 2;
constexpr uint32_t kNegativeStatus = 5;

std::string blockText(std::span<const uint8_t> bytes) {
  std::string text =
      std::format("{} {}:", display_text::withThousands(bytes.size()), bytes.size() == 1 ? "byte" : "bytes");
  for (const uint8_t byte : bytes) std::format_to(std::back_inserter(text), " {:02X}", byte);
  return text;
}

}

void SdDataLines::arm(const SdTransfer& transfer, uint64_t at, uint64_t before) {
  stop(at, before, false);
  transfer_ = transfer;
  blocksLeft_ = transfer.blocks;
  state_ = State::waitIdle;
}

void SdDataLines::stop(uint64_t at, uint64_t before, bool asked) {
  if (blockOpen()) {
    if (!(asked && transfer_.openEnded)) error(before, at, NativeSdBus::kClassBlockCut);
    blocks_.put(at, at + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  }
  state_ = State::off;
}

void SdDataLines::clock(uint64_t at, uint64_t before, uint32_t levels) {
  switch (state_) {
    case State::off: return;
    case State::waitIdle:
      if ((levels & 1u) != 0) state_ = State::waitStart;
      return;
    case State::waitStart: return startBlock(at, levels);
    case State::data: return takeData(at, levels);
    case State::crc: return takeCrc(levels);
    case State::end: return endBlock(at, before, levels);
    case State::waitStatus: return awaitStatusStart(at, before, levels);
    case State::status: return takeStatus(at, before, levels);
  }
}

void SdDataLines::finish(uint64_t lastClock, uint64_t samples) {
  if (!blockOpen()) return;
  out_.emit(lastClock, samples, NativeSdBus::kRowErrors, NativeSdBus::kClassBlockCut, 0);
  blocks_.put(samples - 1, samples, plugin::kItemBoundary, 0, plugin::kItemDamaged);
}

uint64_t SdDataLines::oldestOpen() const {
  return blockOpen() || state_ == State::status ? start_ : UINT64_MAX;
}

void SdDataLines::error(uint64_t before, uint64_t at, uint32_t cls, uint64_t value) {
  out_.emit(before, at + 1, NativeSdBus::kRowErrors, cls, value);
}

void SdDataLines::startBlock(uint64_t at, uint32_t levels) {
  if (transfer_.widthFromStartBits) transfer_.width = levels == 0 ? 4 : 1;
  if ((levels & lineMask()) != 0) return;
  start_ = at;
  count_ = 0;
  byte_ = 0;
  bitsOfByte_ = 0;
  bytes_.clear();
  computed_.fill(0);
  received_.fill(0);
  state_ = State::data;
  blocks_.put(at, at + 1, plugin::kItemBegin, transfer_.write ? 1 : 0);
}

void SdDataLines::takeData(uint64_t at, uint32_t levels) {
  for (uint32_t line = 0; line < transfer_.width; ++line) {
    computed_[line] = sdCrc16(computed_[line], (levels >> line & 1u) != 0);
  }
  if (bitsOfByte_ == 0) byteStart_ = at;
  byte_ = (byte_ << transfer_.width | (levels & lineMask())) & 0xFF;
  bitsOfByte_ += transfer_.width;
  if (bitsOfByte_ < 8) return;
  bitsOfByte_ = 0;
  bytes_.push_back(static_cast<uint8_t>(byte_));
  blocks_.put(byteStart_, at + 1, plugin::kItemData, byte_);
  if (bytes_.size() == transfer_.bytes) state_ = State::crc;
}

void SdDataLines::takeCrc(uint32_t levels) {
  for (uint32_t line = 0; line < transfer_.width; ++line) {
    received_[line] = static_cast<uint16_t>(received_[line] << 1 | (levels >> line & 1u));
  }
  if (++count_ == kCrcBits) state_ = State::end;
}

void SdDataLines::endBlock(uint64_t at, uint64_t before, uint32_t levels) {
  const std::string text = blockText(bytes_);
  out_.emitBytes(start_, at + 1, NativeSdBus::kRowData, NativeSdBus::kClassBlock,
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
  bool damaged = false;
  for (uint32_t line = 0; line < transfer_.width; ++line) {
    if (computed_[line] == received_[line]) continue;
    error(before, at, NativeSdBus::kClassWrongCrc16 + line);
    damaged = true;
  }
  if ((levels & lineMask()) != lineMask()) {
    error(before, at, NativeSdBus::kClassWrongEndBit);
    damaged = true;
  }
  blocks_.put(at, at + 1, plugin::kItemBoundary, 0, damaged ? plugin::kItemDamaged : 0);
  if (!transfer_.write) return afterBlock();
  count_ = 0;
  state_ = State::waitStatus;
}

void SdDataLines::awaitStatusStart(uint64_t at, uint64_t before, uint32_t levels) {
  if ((levels & 1u) == 0) {
    start_ = at;
    count_ = 0;
    status_ = 0;
    state_ = State::status;
    return;
  }
  if (++count_ <= kStatusClocks) return;
  error(before, at, NativeSdBus::kClassNoCrcStatus);
  afterBlock();
}

void SdDataLines::takeStatus(uint64_t at, uint64_t before, uint32_t levels) {
  if (count_ < kStatusBits) {
    status_ = status_ << 1 | (levels & 1u);
    ++count_;
    return;
  }
  out_.emit(start_, at + 1, NativeSdBus::kRowData, NativeSdBus::kClassCrcStatus, status_);
  if (status_ == kNegativeStatus) error(before, at, NativeSdBus::kClassNegativeCrcStatus);
  if (status_ != kNegativeStatus && status_ != kPositiveStatus) {
    error(before, at, NativeSdBus::kClassWrongCrcStatus, status_);
  }
  if ((levels & 1u) == 0) error(before, at, NativeSdBus::kClassWrongEndBit);
  afterBlock();
}

void SdDataLines::afterBlock() {
  if (blocksLeft_ != 0 && --blocksLeft_ == 0) {
    state_ = State::off;
    return;
  }
  state_ = transfer_.write ? State::waitIdle : State::waitStart;
}

}
