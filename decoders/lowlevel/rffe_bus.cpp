/*
 * SPDX-License-Identifier: MIT
 */

#include "rffe_bus.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <span>

#include "native_rffe.h"
#include "rffe_registers.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kTargetBits = 4;
constexpr uint32_t kByteBits = 8;
constexpr uint32_t kMaskedWriteCode = 0x19;

struct Form {
  MipiCommand command;
  uint32_t cls;
  uint32_t fieldTag;
};

constexpr std::array<Form, 7> kForms{{
    {MipiCommand::registerZeroWrite, NativeRffe::kClassRegisterZeroWrite, NativeRffe::kClassData},
    {MipiCommand::registerWrite, NativeRffe::kClassRegisterWrite, NativeRffe::kClassRegister},
    {MipiCommand::registerRead, NativeRffe::kClassRegisterRead, NativeRffe::kClassRegister},
    {MipiCommand::extendedWrite, NativeRffe::kClassExtendedWrite, NativeRffe::kClassByteCount},
    {MipiCommand::extendedRead, NativeRffe::kClassExtendedRead, NativeRffe::kClassByteCount},
    {MipiCommand::longWrite, NativeRffe::kClassLongWrite, NativeRffe::kClassByteCount},
    {MipiCommand::longRead, NativeRffe::kClassLongRead, NativeRffe::kClassByteCount},
}};

}

void RffeBus::sequenceStart(uint64_t begin, uint64_t end) {
  cut(end);
  emit(begin, end, NativeRffe::kRowBus, NativeRffe::kClassSequenceStart);
  begin_ = begin;
  request_ = {};
  sequence_.start(begin);
  sequence_.expect({MipiPartKind::field, NativeRffe::kClassTarget, kTargetBits});
  sequence_.expect({MipiPartKind::command});
}

void RffeBus::cut(uint64_t at) {
  if (!sequence_.expects()) return;
  const uint64_t from = sequence_.lastBitBegin();
  emit(from, (std::max)(at, from + 1), NativeRffe::kRowErrors, NativeRffe::kClassSequenceCut);
  sequence_.stop();
}

void RffeBus::rest(uint64_t at) { cut(at); }

void RffeBus::bit(const MipiBit& bit) {
  if (!sequence_.expects()) return;
  if (showBits_) emit(bit.begin, bit.end, NativeRffe::kRowBits, NativeRffe::kClassBit, bit.level ? 1 : 0);
  const std::optional<MipiRead> read = sequence_.take(bit);
  if (!read) return;
  switch (read->part.kind) {
    case MipiPartKind::field: return field(*read);
    case MipiPartKind::command: return command(*read);
    case MipiPartKind::parity: return parity(*read);
    case MipiPartKind::busPark: return busPark(*read);
  }
}

void RffeBus::field(const MipiRead& read) {
  uint32_t cls = read.part.tag;
  uint32_t value = read.value;
  switch (cls) {
    case NativeRffe::kClassTarget:
      request_.target = value;
      if (value == 0) cls = NativeRffe::kClassBroadcast;
      break;
    case NativeRffe::kClassByteCount:
      expectCountedFrames(++value);
      break;
    case NativeRffe::kClassRegister:
    case NativeRffe::kClassRegisterLow:
      request_.address = request_.address << kByteBits | value;
      break;
    case NativeRffe::kClassRegisterHigh:
      request_.address = value;
      break;
    case NativeRffe::kClassMask:
      request_.mask = static_cast<uint8_t>(value);
      break;
    default:
      request_.data.emplace_back(static_cast<uint8_t>(value));
  }
  emit(read.begin, read.end, NativeRffe::kRowFrames, cls, value);
}

void RffeBus::expectAddressFrame(uint32_t tag) {
  sequence_.expect({MipiPartKind::field, tag, kByteBits});
  sequence_.expect({MipiPartKind::parity, NativeRffe::kClassWrongAddressParity});
}

void RffeBus::expectDataFrame(uint32_t tag, bool fromTarget) {
  sequence_.expect({MipiPartKind::field, tag, kByteBits, fromTarget});
  sequence_.expect({MipiPartKind::parity, NativeRffe::kClassWrongDataParity, 1, fromTarget});
}

void RffeBus::command(const MipiRead& read) {
  const auto form = std::ranges::find(kForms, read.code.command, &Form::command);
  const bool masked = form == kForms.end() && read.code.code == kMaskedWriteCode;
  const MipiPart commandParity{MipiPartKind::parity, NativeRffe::kClassWrongCommandParity};
  if (form == kForms.end() && !masked) {
    emit(read.begin, read.end, NativeRffe::kRowFrames, NativeRffe::kClassUnknownCommand, read.code.code);
    emit(read.begin, read.end, NativeRffe::kRowErrors, NativeRffe::kClassUnknownCommand, read.code.code);
    request_.broken = true;
    sequence_.expect(commandParity);
    return;
  }
  request_.commandClass = masked ? NativeRffe::kClassMaskedWrite : form->cls;
  emit(read.begin, read.end, NativeRffe::kRowFrames, request_.commandClass);

  if (!masked) sequence_.expect({MipiPartKind::field, form->fieldTag, kByteBits - read.code.bits});
  sequence_.expect(commandParity);
  switch (request_.commandClass) {
    case NativeRffe::kClassRegisterWrite:
      expectDataFrame(NativeRffe::kClassData);
      break;
    case NativeRffe::kClassRegisterRead:
      sequence_.expect({MipiPartKind::busPark});
      expectDataFrame(NativeRffe::kClassReadData, true);
      break;
    case NativeRffe::kClassMaskedWrite:
      expectAddressFrame(NativeRffe::kClassRegister);
      expectDataFrame(NativeRffe::kClassMask);
      expectDataFrame(NativeRffe::kClassData);
      break;
    case NativeRffe::kClassRegisterZeroWrite: break;
    default: return;
  }
  sequence_.expect({MipiPartKind::busPark});
}

void RffeBus::expectCountedFrames(uint32_t count) {
  const uint32_t cls = request_.commandClass;
  const bool reads = cls == NativeRffe::kClassExtendedRead || cls == NativeRffe::kClassLongRead;
  request_.longAddress = cls == NativeRffe::kClassLongWrite || cls == NativeRffe::kClassLongRead;
  if (request_.longAddress) {
    expectAddressFrame(NativeRffe::kClassRegisterHigh);
    expectAddressFrame(NativeRffe::kClassRegisterLow);
  } else {
    expectAddressFrame(NativeRffe::kClassRegister);
  }
  if (reads) sequence_.expect({MipiPartKind::busPark});
  for (uint32_t i = 0; i < count; ++i) {
    expectDataFrame(reads ? NativeRffe::kClassReadData : NativeRffe::kClassData, reads);
  }
  sequence_.expect({MipiPartKind::busPark});
}

void RffeBus::parity(const MipiRead& read) {
  emit(read.begin, read.end, NativeRffe::kRowFrames, NativeRffe::kClassParity, read.value);
  if (read.part.fromTarget && read.frameValue == 0 && read.value == 0) {
    request_.data.back().reset();
    emit(read.frameBegin, read.end, NativeRffe::kRowErrors, NativeRffe::kClassNoResponse, request_.target);
  } else if (!read.parityHolds) {
    request_.broken = true;
    emit(read.begin, read.end, NativeRffe::kRowErrors, read.part.tag, read.frameValue);
  }
}

void RffeBus::busPark(const MipiRead& read) {
  emit(read.begin, read.end, NativeRffe::kRowFrames, NativeRffe::kClassBusPark);
  if (read.value != 0) emit(read.begin, read.end, NativeRffe::kRowErrors, NativeRffe::kClassWrongBusPark);
  if (!sequence_.expects() && !request_.broken) tellOperation(read.end);
}

std::string RffeBus::operationText() const {
  std::string text = request_.longAddress ? std::format("0x{:04X}", request_.address)
                                          : std::format("0x{:02X}", request_.address);
  if (const std::string_view name = rffeRegisterName(request_.address); !name.empty()) {
    std::format_to(std::back_inserter(text), " {}", name);
  }
  if (request_.target == 0) {
    text += " of all targets";
  } else {
    std::format_to(std::back_inserter(text), " of target 0x{:X}", request_.target);
  }
  if (std::ranges::none_of(request_.data, [](const auto& byte) { return byte.has_value(); })) {
    return text + ": no response";
  }
  text += ':';
  for (const std::optional<uint8_t>& byte : request_.data) {
    if (byte) {
      std::format_to(std::back_inserter(text), " {:02X}", *byte);
    } else {
      text += " --";
    }
  }
  if (request_.mask) {
    std::format_to(std::back_inserter(text), ", mask {:02X}", *request_.mask);
  } else if (const std::optional<uint8_t>& first = request_.data.front()) {
    if (const std::string words = rffeRegisterWords(request_.address, *first); !words.empty()) {
      std::format_to(std::back_inserter(text), " ({})", words);
    }
  }
  return text;
}

void RffeBus::tellOperation(uint64_t end) {
  const std::string text = operationText();
  out_.emitBytes(begin_, end, NativeRffe::kRowOperations, NativeRffe::operationOf(request_.commandClass),
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
