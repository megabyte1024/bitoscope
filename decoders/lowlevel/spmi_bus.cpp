/*
 * SPDX-License-Identifier: MIT
 */

#include "spmi_bus.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <utility>

#include "native_spmi.h"

namespace bitoscope::decoders_lowlevel {

struct SpmiCommand {
  uint32_t cls;
  MipiCommand shortForm;
  uint32_t byte = 0;
  uint32_t fieldTag = 0;
  uint32_t addressBytes = 0;
  uint32_t dataBytes = 0;
  bool reads = false;
  bool countsData = false;
  bool namesRegister = true;
  bool ofController = false;
  bool framesKnown = true;
};

namespace {

constexpr uint32_t kDeviceBits = 4;

using N = NativeSpmi;

constexpr MipiFrameTags kTags{.address = N::kClassRegister,
                              .addressHigh = N::kClassRegisterHigh,
                              .addressLow = N::kClassRegisterLow,
                              .addressParity = N::kClassWrongAddressParity,
                              .data = N::kClassData,
                              .readData = N::kClassReadData,
                              .dataParity = N::kClassWrongDataParity};

constexpr std::array<SpmiCommand, 17> kCommands{{
    {.cls = N::kClassRegisterZeroWrite, .shortForm = MipiCommand::registerZeroWrite, .fieldTag = N::kClassData},
    {.cls = N::kClassRegisterWrite, .shortForm = MipiCommand::registerWrite, .fieldTag = N::kClassRegister,
     .dataBytes = 1},
    {.cls = N::kClassRegisterRead, .shortForm = MipiCommand::registerRead, .fieldTag = N::kClassRegister,
     .dataBytes = 1, .reads = true},
    {.cls = N::kClassExtendedWrite, .shortForm = MipiCommand::extendedWrite, .fieldTag = N::kClassByteCount,
     .addressBytes = 1, .countsData = true},
    {.cls = N::kClassExtendedRead, .shortForm = MipiCommand::extendedRead, .fieldTag = N::kClassByteCount,
     .addressBytes = 1, .reads = true, .countsData = true},
    {.cls = N::kClassLongWrite, .shortForm = MipiCommand::longWrite, .fieldTag = N::kClassByteCount,
     .addressBytes = 2, .countsData = true},
    {.cls = N::kClassLongRead, .shortForm = MipiCommand::longRead, .fieldTag = N::kClassByteCount,
     .addressBytes = 2, .reads = true, .countsData = true},
    {.cls = N::kClassReset, .shortForm = MipiCommand::other, .byte = 0x10, .namesRegister = false},
    {.cls = N::kClassSleep, .shortForm = MipiCommand::other, .byte = 0x11, .namesRegister = false},
    {.cls = N::kClassShutdown, .shortForm = MipiCommand::other, .byte = 0x12, .namesRegister = false},
    {.cls = N::kClassWakeup, .shortForm = MipiCommand::other, .byte = 0x13, .namesRegister = false},
    {.cls = N::kClassAuthenticate, .shortForm = MipiCommand::other, .byte = 0x14, .namesRegister = false,
     .framesKnown = false},
    {.cls = N::kClassControllerRead, .shortForm = MipiCommand::other, .byte = 0x15, .addressBytes = 1,
     .dataBytes = 1, .reads = true, .ofController = true},
    {.cls = N::kClassControllerWrite, .shortForm = MipiCommand::other, .byte = 0x16, .addressBytes = 1,
     .dataBytes = 1, .ofController = true},
    {.cls = N::kClassTransferOwnership, .shortForm = MipiCommand::other, .byte = 0x1A, .namesRegister = false,
     .ofController = true, .framesKnown = false},
    {.cls = N::kClassControllerDescriptorRead, .shortForm = MipiCommand::other, .byte = 0x1B,
     .namesRegister = false, .ofController = true, .framesKnown = false},
    {.cls = N::kClassTargetDescriptorRead, .shortForm = MipiCommand::other, .byte = 0x1C, .namesRegister = false,
     .framesKnown = false},
}};

const SpmiCommand* commandOf(const MipiCode& code) {
  const auto found = std::ranges::find_if(kCommands, [&code](const SpmiCommand& known) {
    return known.shortForm == code.command && (code.command != MipiCommand::other || known.byte == code.code);
  });
  return found == kCommands.end() ? nullptr : &*found;
}

}

void SpmiBus::sequenceStart(uint64_t begin, uint64_t end) {
  cut(end);
  emit(begin, end, N::kRowBus, N::kClassSequenceStart);
  arbitration_.stop();
  idle_ = false;
  acknowledgePossible_ = false;
  acknowledging_ = false;
  begin_ = openSince_ = begin;
  request_ = {};
  sequence_.start(begin);
  sequence_.expect({MipiPartKind::field, N::kClassAddress, kDeviceBits});
  sequence_.expect({MipiPartKind::command});
}

void SpmiBus::clockStarts(uint64_t at, bool sdataBefore) {
  if (std::exchange(acknowledgePossible_, false) && !sdataBefore) {
    idle_ = false;
    acknowledging_ = true;
    openSince_ = at;
    sequence_.resume(at);
    sequence_.expect({MipiPartKind::field, N::kClassAck, 1, true});
    sequence_.expect({MipiPartKind::busPark});
    return;
  }
  if (idle_ && sdataBefore) {
    idle_ = false;
    arbitration_.start(at);
  }
}

void SpmiBus::cut(uint64_t at) {
  if (!sequence_.expects()) return;
  const uint64_t from = sequence_.lastBitBegin();
  emit(from, (std::max)(at, from + 1), N::kRowErrors, N::kClassSequenceCut);
  sequence_.stop();
}

void SpmiBus::rest(uint64_t at) {
  cut(at);
  arbitration_.stop();
  idle_ = true;
  acknowledgePossible_ = false;
  acknowledging_ = false;
}

uint64_t SpmiBus::oldestOpen() const {
  return (std::min)(sequence_.expects() ? openSince_ : UINT64_MAX, arbitration_.oldestOpen());
}

void SpmiBus::bit(const MipiBit& bit) {
  if (sequence_.expects()) return sequenceBit(bit);
  if (const auto won = arbitration_.take(bit)) emit(won->begin, won->end, N::kRowBus, won->cls, won->target);
}

void SpmiBus::sequenceBit(const MipiBit& bit) {
  if (showBits_) emit(bit.begin, bit.end, N::kRowBits, N::kClassBit, bit.level ? 1 : 0);
  const std::optional<MipiRead> read = sequence_.take(bit);
  if (!read) return;
  switch (read->part.kind) {
    case MipiPartKind::field: return field(*read);
    case MipiPartKind::command: return command(*read);
    case MipiPartKind::parity: return parity(*read);
    case MipiPartKind::busPark: return busPark(*read);
  }
}

void SpmiBus::field(const MipiRead& read) {
  uint32_t value = read.value;
  switch (read.part.tag) {
    case N::kClassAddress:
      request_.device = value;
      break;
    case N::kClassByteCount:
      ++value;
      sequence_.expectTransfer(kTags, {.addressBytes = request_.command->addressBytes,
                                       .dataBytes = value,
                                       .reads = request_.command->reads});
      break;
    case N::kClassRegisterHigh:
    case N::kClassRegister:
    case N::kClassRegisterLow:
      request_.address = request_.address << kMipiByteBits | value;
      break;
    case N::kClassAck: {
      const uint32_t cls = value != 0 ? N::kClassAck : N::kClassNack;
      emit(read.begin, read.end, N::kRowFrames, cls, request_.device);
      if (value == 0) emit(read.begin, read.end, N::kRowErrors, cls, request_.device);
      return;
    }
    default:
      request_.data.emplace_back(static_cast<uint8_t>(value));
  }
  emit(read.begin, read.end, N::kRowFrames, read.part.tag, value);
}

void SpmiBus::command(const MipiRead& read) {
  request_.command = commandOf(read.code);
  const MipiPart commandParity{MipiPartKind::parity, N::kClassWrongCommandParity};
  if (request_.command == nullptr) {
    emit(read.begin, read.end, N::kRowFrames, N::kClassUnknownCommand, read.code.code);
    emit(read.begin, read.end, N::kRowErrors, N::kClassUnknownCommand, read.code.code);
    request_.broken = true;
    sequence_.expect(commandParity);
    return;
  }
  const SpmiCommand& known = *request_.command;
  emit(read.begin, read.end, N::kRowFrames, known.cls);
  if (known.fieldTag != 0) {
    sequence_.expect({MipiPartKind::field, known.fieldTag, kMipiByteBits - read.code.bits});
  }
  sequence_.expect(commandParity);
  if (known.framesKnown && !known.countsData) {
    sequence_.expectTransfer(kTags,
                             {.addressBytes = known.addressBytes, .dataBytes = known.dataBytes, .reads = known.reads});
  }
}

void SpmiBus::parity(const MipiRead& read) {
  emit(read.begin, read.end, N::kRowFrames, N::kClassParity, read.value);
  if (read.leftParked()) {
    request_.data.back().reset();
    emit(read.frameBegin, read.end, N::kRowErrors, N::kClassNoResponse, request_.device);
  } else if (!read.parityHolds) {
    request_.broken = true;
    emit(read.begin, read.end, N::kRowErrors, read.part.tag, read.frameValue);
  }
  if (!sequence_.expects() && !request_.broken) tellOperation(read.end);
}

void SpmiBus::busPark(const MipiRead& read) {
  emit(read.begin, read.end, N::kRowFrames, N::kClassBusPark);
  if (read.value != 0) emit(read.begin, read.end, N::kRowErrors, N::kClassWrongBusPark);
  if (sequence_.expects()) return;
  idle_ = true;
  if (std::exchange(acknowledging_, false)) return;
  acknowledgePossible_ = !request_.command->reads;
  if (!request_.broken) tellOperation(read.end);
}

std::string SpmiBus::operationText() const {
  const SpmiCommand& known = *request_.command;
  const std::string who = std::format("{} 0x{:X}", known.ofController ? "controller" : "target", request_.device);
  if (!known.namesRegister) return who;
  const std::string address = known.addressBytes == 2 ? std::format("0x{:04X}", request_.address)
                                                      : std::format("0x{:02X}", request_.address);
  if (std::ranges::none_of(request_.data, [](const auto& byte) { return byte.has_value(); })) {
    return std::format("{} of {}: no response", address, who);
  }
  return std::format("{} of {}:{}", address, who, mipiBytesText(request_.data));
}

void SpmiBus::tellOperation(uint64_t end) {
  const std::string text = operationText();
  out_.emitBytes(begin_, end, N::kRowOperations, N::operationOf(request_.command->cls),
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
