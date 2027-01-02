/*
 * SPDX-License-Identifier: MIT
 */

#include <format>
#include <string>
#include <string_view>

#include "i3c_bus.h"
#include "i3c_commands.h"
#include "native_i3c.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint8_t kBroadcastAddress = 0x7E;
constexpr uint8_t kHotJoinAddress = 0x02;
constexpr uint8_t kFirstAssignableAddress = 0x03;

std::string_view direction(bool read) { return read ? "from" : "to"; }

std::string_view answerName(bool ack) { return ack ? "ACK" : "NACK"; }

uint32_t commandClass(uint8_t code) {
  if (findI3cCommand(code) != nullptr) return NativeI3c::kClassNamedCommand + code;
  return isVendorI3cCommand(code) ? NativeI3c::kClassVendorCommand : NativeI3c::kClassCommand;
}

std::string commandName(uint8_t code) {
  if (const I3cCommand* known = findI3cCommand(code)) return std::string(known->name);
  return std::format("{} 0x{:02X}", isVendorI3cCommand(code) ? "Vendor command" : "Command", code);
}

bool setsAddress(uint8_t code) { return code == kI3cSetDasa || code == kI3cSetNewDa; }

}

void I3cBus::startSegment(uint64_t rise, uint64_t end, bool ack) {
  if (address_ == kBroadcastAddress && !read_) {
    command_.reset();
    segment_ = Segment::commandCode;
    operations_.openUnnamed(headerBegin_);
    if (!ack) emit(rise, end, NativeI3c::kRowErrors, NativeI3c::kClassNoAck, address_);
  } else if (address_ == kBroadcastAddress) {
    startAssignment(end, ack);
  } else if (command_ && command_->code >= kI3cFirstDirect && !afterStart_) {
    startTarget(rise, end, ack);
  } else {
    command_.reset();
    startPrivate(end, ack);
  }
}

void I3cBus::startAssignment(uint64_t end, bool ack) {
  command_.reset();
  segment_ = Segment::none;
  operations_.openUnnamed(headerBegin_);
  if (ack) {
    phase_ = Phase::provisionedId;
  } else if (assignmentArmed_) {
    operations_.rename("ENTDAA: no target");
    operations_.close(end, false);
    assignmentArmed_ = false;
  }
}

void I3cBus::startTarget(uint64_t rise, uint64_t end, bool ack) {
  segment_ = Segment::directTarget;
  command_->bytes = 0;
  const uint8_t code = command_->code;
  operations_.open(headerBegin_, std::format("{} {} 0x{:02X}", commandName(code), direction(read_), address_));
  if (command_->defining) operations_.extend(std::format(", defining byte {:02X}", *command_->defining));
  if (!ack) {
    operations_.sayNack();
    if (!read_ || nackedRead_ == address_) emit(rise, end, NativeI3c::kRowErrors, NativeI3c::kClassNoAck, address_);
    nackedRead_ = read_ ? std::optional(address_) : std::nullopt;
    return;
  }
  nackedRead_.reset();
  if (code == kI3cRstDaaDirect) {
    assigned_.reset(address_);
  } else if (code != kI3cSetDasa) {
    assigned_.set(address_);
  }
}

void I3cBus::startPrivate(uint64_t end, bool ack) {
  segment_ = Segment::privateData;
  const bool known = assigned_[address_];
  if (afterStart_ && !read_ && address_ == kHotJoinAddress) {
    emit(headerBegin_, end, NativeI3c::kRowBus, NativeI3c::kClassHotJoin);
    operations_.open(headerBegin_, std::format("Hot-join request: {}", answerName(ack)));
    operations_.keepDataSilent();
    return;
  }
  const bool interrupt = afterStart_ && read_ && address_ >= kFirstAssignableAddress && (known || fast_);
  if (interrupt || (afterStart_ && !read_ && known)) {
    pending_ = Pending{interrupt, headerBegin_, address_, ack};
  }
  operations_.open(headerBegin_, interrupt
                                     ? std::format("In-band interrupt or read from 0x{:02X}", address_)
                                     : std::format("{} 0x{:02X}", read_ ? "Read from" : "Write to", address_));
  if (!ack) {
    operations_.sayNack();
  } else {
    operations_.sayNoData();
  }
}

void I3cBus::takeByte(uint64_t end) {
  switch (segment_) {
    case Segment::commandCode: return takeCommand(end);
    case Segment::privateData: return operations_.add(wordBegin_, end, byte_);
    case Segment::broadcast:
    case Segment::directDefining:
    case Segment::directTarget: return takeCommandByte(end);
    case Segment::none: return;
  }
}

void I3cBus::takeCommand(uint64_t end) {
  command_ = Command{byte_};
  nackedRead_.reset();
  segment_ = byte_ >= kI3cFirstDirect ? Segment::directDefining : Segment::broadcast;
  if (byte_ == kI3cRstDaa) assigned_.reset();
  if (byte_ == kI3cEntDaa) {
    assignmentArmed_ = true;
    segment_ = Segment::none;
    operations_.drop();
  } else if (byte_ >= kI3cFirstEnterHdr && byte_ <= kI3cLastEnterHdr) {
    enterHdr(end);
  } else if (segment_ == Segment::broadcast) {
    operations_.rename(commandName(byte_));
  } else {
    operations_.drop();
  }
}

void I3cBus::takeCommandByte(uint64_t end) {
  if (definingByteNext()) {
    command_->defining = byte_;
    if (segment_ == Segment::broadcast) operations_.extend(std::format(", defining byte {:02X}", byte_));
  } else if (addressByteNext()) {
    takeAddress();
  } else if (segment_ != Segment::directDefining) {
    operations_.add(wordBegin_, end, byte_);
  }
  ++command_->bytes;
}

void I3cBus::takeAddress() {
  const uint8_t code = command_->code;
  const uint8_t given = byte_ >> 1;
  if (code == kI3cSetNewDa) assigned_.reset(address_);
  assigned_.set(given);
  operations_.rename(std::format("{} 0x{:02X} to 0x{:02X}", commandName(code), address_, given));
  operations_.keepDataSilent();
}

void I3cBus::enterHdr(uint64_t end) {
  hdrMode_ = byte_ - kI3cFirstEnterHdr;
  emit(wordBegin_, end, NativeI3c::kRowBus, NativeI3c::kClassHdrEntry, hdrMode_);
  operations_.rename(commandName(byte_));
  operations_.close(end, false);
  hdr_ = true;
  hdrPiece_ = end;
  hdrClocks_ = 0;
  command_.reset();
  segment_ = Segment::none;
}

bool I3cBus::definingByteNext() const {
  if (!command_ || command_->bytes != 0) return false;
  if (segment_ == Segment::directDefining) return true;
  const I3cCommand* known = findI3cCommand(command_->code);
  return segment_ == Segment::broadcast && known != nullptr && known->broadcastDefiningByte;
}

bool I3cBus::addressByteNext() const {
  return segment_ == Segment::directTarget && command_->bytes == 0 && setsAddress(command_->code) && !read_;
}

void I3cBus::showByte(uint64_t end) {
  uint32_t cls = read_ ? NativeI3c::kClassDataRead : NativeI3c::kClassDataWrite;
  uint64_t shown = byte_;
  if (segment_ == Segment::commandCode) {
    cls = commandClass(byte_);
  } else if (definingByteNext()) {
    cls = NativeI3c::kClassDefiningByte;
  } else if (addressByteNext()) {
    cls = NativeI3c::kClassDynamicAddress;
    shown = byte_ >> 1;
  }
  emit(wordBegin_, end, NativeI3c::kRowBytes, cls, shown);
  if (cls == NativeI3c::kClassCommand) {
    emit(wordBegin_, end, NativeI3c::kRowErrors, NativeI3c::kClassUnknownCommand, byte_);
  }
}

void I3cBus::provePending(uint64_t end) {
  if (pending_->interrupt) {
    emit(pending_->begin, end, NativeI3c::kRowBus, NativeI3c::kClassInterruptOrRead, pending_->address);
  }
  pending_.reset();
}

void I3cBus::answerPending(uint64_t end, bool atCondition) {
  if (!pending_) return;
  const Pending pending = *pending_;
  pending_.reset();
  if (pending.interrupt) {
    const bool proven = atCondition && pending.ack && assigned_[pending.address];
    emit(pending.begin, end, NativeI3c::kRowBus,
         proven ? NativeI3c::kClassInterrupt : NativeI3c::kClassInterruptOrRead, pending.address);
    if (proven) {
      operations_.open(pending.begin, std::format("In-band interrupt from 0x{:02X}", pending.address));
    }
  } else if (atCondition) {
    emit(pending.begin, end, NativeI3c::kRowBus, NativeI3c::kClassRoleRequest, pending.address);
    operations_.open(pending.begin, std::format("Controller role request or empty write from 0x{:02X}: {}",
                                                pending.address, answerName(pending.ack)));
  }
}

}
