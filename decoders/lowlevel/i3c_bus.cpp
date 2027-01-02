/*
 * SPDX-License-Identifier: MIT
 */

#include "i3c_bus.h"

#include <algorithm>
#include <bit>
#include <format>

#include "native_i3c.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kByteBits = 8;
constexpr uint32_t kProvisionedIdBits = 48;
constexpr uint32_t kBcrEnd = kProvisionedIdBits + kByteBits;
constexpr uint32_t kDcrEnd = kBcrEnd + kByteBits;
constexpr uint32_t kAddressBits = 7;
constexpr uint32_t kHdrPieceClocks = 4096;

bool oddParityBit(uint8_t value) { return std::popcount(value) % 2 == 0; }

}

void I3cBus::rise(uint64_t at) {
  if (!hdr_) return;
  if (!hdrPiece_) {
    hdrPiece_ = at;
    hdrClocks_ = 0;
  } else if (++hdrClocks_ == kHdrPieceClocks) {
    endHdrPiece(at);
    hdrPiece_ = at;
    hdrClocks_ = 0;
  }
}

void I3cBus::bit(uint64_t rise, uint64_t fall, bool level) {
  if (!takesBits()) return;
  if (bits_ == 0) fast_ = true;
  fast_ = fast_ && fall - rise < shortHigh_;
  takeBit(rise, fall, level);
}

void I3cBus::takeBit(uint64_t rise, uint64_t end, bool level) {
  if (showBits_) emit(rise, end, NativeI3c::kRowBits, NativeI3c::kClassBit, level ? 1 : 0);
  if (bits_ == 0) {
    wordBegin_ = rise;
    value_ = 0;
  }
  if (phase_ != Phase::provisionedId && bits_ == kByteBits) {
    ninth(rise, end, level);
    bits_ = 0;
    return;
  }
  value_ = (value_ << 1) | (level ? 1u : 0u);
  ++bits_;
  if (pending_ && phase_ == Phase::data) provePending(end);
  if (phase_ == Phase::provisionedId) {
    idBit(rise, end);
  } else if (phase_ == Phase::assignedAddress) {
    addressBit(rise, end, level);
  } else if (bits_ == kByteBits) {
    wordDone(end);
  }
}

void I3cBus::wordDone(uint64_t end) {
  byte_ = static_cast<uint8_t>(value_);
  if (phase_ == Phase::header) {
    address_ = byte_ >> 1;
    read_ = (byte_ & 1u) != 0;
    emit(wordBegin_, end, NativeI3c::kRowBytes, read_ ? NativeI3c::kClassAddressRead : NativeI3c::kClassAddressWrite,
         address_);
    return;
  }
  showByte(end);
}

void I3cBus::idBit(uint64_t rise, uint64_t end) {
  if (bits_ == 1 || bits_ == kProvisionedIdBits + 1 || bits_ == kBcrEnd + 1) partBegin_ = rise;
  if (bits_ == kProvisionedIdBits) {
    provisionedId_ = value_;
    emit(partBegin_, end, NativeI3c::kRowBytes, NativeI3c::kClassProvisionedId, provisionedId_);
  } else if (bits_ == kBcrEnd) {
    bcr_ = static_cast<uint8_t>(value_);
    emit(partBegin_, end, NativeI3c::kRowBytes, NativeI3c::kClassBcr, bcr_);
  } else if (bits_ == kDcrEnd) {
    dcr_ = static_cast<uint8_t>(value_);
    emit(partBegin_, end, NativeI3c::kRowBytes, NativeI3c::kClassDcr, dcr_);
    phase_ = Phase::assignedAddress;
    bits_ = 0;
  }
}

void I3cBus::addressBit(uint64_t rise, uint64_t end, bool level) {
  if (bits_ == kAddressBits) {
    address_ = static_cast<uint8_t>(value_);
    emit(wordBegin_, end, NativeI3c::kRowBytes, NativeI3c::kClassDynamicAddress, address_);
  } else if (bits_ == kByteBits) {
    emit(rise, end, NativeI3c::kRowBytes, NativeI3c::kClassParityBit, level ? 1 : 0);
    if (level != oddParityBit(address_)) {
      emit(rise, end, NativeI3c::kRowErrors, NativeI3c::kClassWrongParity, address_);
    }
  }
}

bool I3cBus::provenI3c() const {
  const bool insideCommand = segment_ == Segment::commandCode || segment_ == Segment::broadcast ||
                             segment_ == Segment::directDefining || segment_ == Segment::directTarget;
  return insideCommand || assigned_[address_] || fast_;
}

void I3cBus::ninth(uint64_t rise, uint64_t end, bool level) {
  switch (phase_) {
    case Phase::header: return addressAnswered(rise, end, !level);
    case Phase::data: return dataDone(rise, end, level);
    default: return assigned(rise, end, !level);
  }
}

void I3cBus::addressAnswered(uint64_t rise, uint64_t end, bool ack) {
  emit(rise, end, NativeI3c::kRowBytes, ack ? NativeI3c::kClassAck : NativeI3c::kClassNack);
  headerBegin_ = wordBegin_;
  phase_ = Phase::data;
  startSegment(rise, end, ack);
}

void I3cBus::dataDone(uint64_t rise, uint64_t end, bool level) {
  if (!provenI3c()) {
    emit(rise, end, NativeI3c::kRowBytes, NativeI3c::kClassNinthBit, level ? 1 : 0);
  } else if (read_) {
    emit(rise, end, NativeI3c::kRowBytes, level ? NativeI3c::kClassMoreData : NativeI3c::kClassEndOfData);
  } else {
    emit(rise, end, NativeI3c::kRowBytes, NativeI3c::kClassParityBit, level ? 1 : 0);
    if (level != oddParityBit(byte_)) {
      emit(rise, end, NativeI3c::kRowErrors, NativeI3c::kClassWrongParity, byte_);
    }
  }
  takeByte(end);
}

void I3cBus::assigned(uint64_t rise, uint64_t end, bool ack) {
  emit(rise, end, NativeI3c::kRowBytes, ack ? NativeI3c::kClassAck : NativeI3c::kClassNack);
  if (ack) {
    assigned_.set(address_);
  } else {
    emit(rise, end, NativeI3c::kRowErrors, NativeI3c::kClassNoAck, address_);
  }
  operations_.rename(std::format("ENTDAA: {}0x{:02X} to ID {:012X}, BCR {:02X}, DCR {:02X}",
                                 ack ? "" : "NACK for ", address_, provisionedId_, bcr_, dcr_));
  operations_.close(end, false);
  assignmentArmed_ = false;
  phase_ = Phase::data;
  segment_ = Segment::none;
}

void I3cBus::endHdrPiece(uint64_t end) {
  if (hdrPiece_ && end > *hdrPiece_) operations_.tell(*hdrPiece_, end, std::format("HDR mode {}", hdrMode_));
  hdrPiece_.reset();
}

void I3cBus::condition(uint64_t at, bool start, std::optional<I3cClock> clock) {
  if (clock && inTransfer_ && readingData() && bits_ == kByteBits && start == clock->level) {
    takeBit(clock->rise, at, clock->level);
  } else if (bits_ > 0) {
    emit(wordBegin_, at, NativeI3c::kRowErrors, NativeI3c::kClassCut);
  }
  bits_ = 0;
  answerPending(at, true);
  operations_.close(at, true);

  uint32_t cls = NativeI3c::kClassStop;
  if (start) cls = inTransfer_ ? NativeI3c::kClassStartRepeat : NativeI3c::kClassStart;
  emit(at, at + 1, NativeI3c::kRowBus, cls);
  afterStart_ = start && !inTransfer_;
  inTransfer_ = start;
  awaitsCondition_ = false;
  phase_ = Phase::header;
  segment_ = Segment::none;
  if (!start) {
    command_.reset();
    assignmentArmed_ = false;
    nackedRead_.reset();
  }
}

void I3cBus::pattern(I3cPattern found, uint64_t begin, uint64_t at) {
  answerPending(at, false);
  operations_.close(at, false);
  bits_ = 0;
  uint32_t cls = NativeI3c::kClassHdrRestart;
  if (found == I3cPattern::hdrExit) cls = NativeI3c::kClassHdrExit;
  if (found == I3cPattern::targetReset) cls = NativeI3c::kClassTargetReset;
  endHdrPiece(at + 1);
  emit(begin, at + 1, NativeI3c::kRowBus, cls);
  if (found == I3cPattern::hdrRestart) {
    hdrPiece_ = at + 1;
    hdrClocks_ = 0;
    return;
  }
  hdr_ = false;
  inTransfer_ = true;
  awaitsCondition_ = true;
  afterStart_ = false;
  command_.reset();
}

void I3cBus::rest(uint64_t at) {
  if (pending_ && pending_->interrupt) answerPending(at, false);
  pending_.reset();
  operations_.flush(at);
  endHdrPiece(at);
}

void I3cBus::finish(uint64_t end) {
  answerPending(end, false);
  operations_.close(end, false);
  endHdrPiece(end);
}

uint64_t I3cBus::oldestOpen() const {
  uint64_t oldest = (std::min)(operations_.oldestOpen(), hdrPiece_.value_or(UINT64_MAX));
  if (bits_ > 0) oldest = (std::min)(oldest, wordBegin_);
  return oldest;
}

}
