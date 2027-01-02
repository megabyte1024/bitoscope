/*
 * SPDX-License-Identifier: MIT
 */

#include "cec_frames.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>

#include "native_cec.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kDataBits = 8;
constexpr size_t kMostBlocks = 16;
constexpr uint8_t kBroadcast = 15;

uint32_t idOf(CecClass cls) { return static_cast<uint32_t>(cls); }

}

void CecFrames::begin(uint64_t at) {
  bytes_.clear();
  begin_ = at;
  end_ = at;
  lastBit_ = at;
  bits_ = 0;
  byte_ = 0;
  eom_ = false;
  isRefused_ = false;
  isComplete_ = false;
}

void CecFrames::bit(uint64_t begin, uint64_t end, bool value) {
  emit(begin, end, NativeCec::kRowBits, idOf(CecClass::bit), value ? 1 : 0);
  const size_t position = bits_ % kBlockBits;
  ++bits_;
  end_ = end;
  lastBit_ = begin;
  if (position < kDataBits) {
    if (position == 0) blockBegin_ = begin;
    byte_ = static_cast<uint8_t>(byte_ << 1 | (value ? 1 : 0));
    if (position == kDataBits - 1) block();
  } else if (position == kDataBits) {
    eom_ = value;
    emit(begin, end, NativeCec::kRowBlocks, idOf(CecClass::eom), value ? 1 : 0);
  } else {
    acknowledge(begin, end, value);
  }
}

void CecFrames::block() {
  bytes_.push_back(byte_);
  if (bytes_.size() == 1) {
    isBroadcast_ = (byte_ & 0x0F) == kBroadcast;
    text(blockBegin_, end_, NativeCec::kRowBlocks, idOf(CecClass::header), cecHeaderText(byte_));
  } else if (bytes_.size() == 2) {
    emit(blockBegin_, end_, NativeCec::kRowBlocks, idOf(CecClass::opcode), byte_);
  } else {
    const CecValue value = cecOperandValue(bytes_);
    emit(blockBegin_, end_, NativeCec::kRowBlocks, value.cls, value.value);
  }
}

void CecFrames::acknowledge(uint64_t begin, uint64_t end, bool value) {
  const bool isGood = value == isBroadcast_;
  const CecClass good = isBroadcast_ ? CecClass::notRefused : CecClass::ack;
  const CecClass bad = isBroadcast_ ? CecClass::refused : CecClass::noAck;
  emit(begin, end, NativeCec::kRowBlocks, idOf(isGood ? good : bad), 0);
  if (!isGood) {
    isRefused_ = true;
    error(begin, end, isBroadcast_ ? CecClass::refusedBroadcast : CecClass::notAcknowledged);
  }
  if (eom_) {
    message(end);
  } else if (bytes_.size() == kMostBlocks) {
    error(begin_, end, CecClass::messageTooLong);
    fail();
    isComplete_ = true;
  }
}

bool CecFrames::isRetry() const {
  return !failedBytes_.empty() && begin_ - failedLastBit_ < retryWithin_ && failedBytes_.size() <= bytes_.size() &&
         std::ranges::equal(failedBytes_, std::span(bytes_).first(failedBytes_.size()));
}

void CecFrames::message(uint64_t end) {
  CecMessage said = cecMessage(bytes_);
  if (isRetry()) said.text += ", retry";
  text(begin_, end, NativeCec::kRowMessages, said.cls, said.text);
  isComplete_ = true;
  if (isRefused_) fail();
}

void CecFrames::cut() {
  if (isComplete_) return;
  if (!isRefused_) error(begin_, end_, CecClass::messageCut);
  fail();
}

void CecFrames::fail() {
  failedBytes_ = bytes_;
  failedLastBit_ = lastBit_;
}

void CecFrames::error(uint64_t begin, uint64_t end, CecClass cls) {
  emit(begin, end, NativeCec::kRowErrors, idOf(cls), 0);
}

void CecFrames::emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value) {
  out_.emit(begin, end, row, cls, value);
}

void CecFrames::text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words) {
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(words.data()), words.size()));
}

}
