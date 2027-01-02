/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_transaction.h"

#include <format>

#include "espi_registers.h"
#include "espi_wires.h"
#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeEspi;

constexpr uint32_t kByteBits = 8;
constexpr uint32_t kTurnAroundClocks = 2;
constexpr uint32_t kResetClocks = 16;
constexpr uint8_t kCrcPolynomial = 0x07;
constexpr uint8_t kNoResponse = 0xFF;
constexpr uint8_t kWaitStateBits = 0xCF;
constexpr uint8_t kWaitState = 0x0F;
constexpr uint8_t kAccept = 0x8;
constexpr uint16_t kPostPort = 0x80;
constexpr uint8_t kCountBits = 0x3F;

uint8_t crcWith(uint8_t crc, uint8_t byte) {
  crc = static_cast<uint8_t>(crc ^ byte);
  for (uint32_t i = 0; i < kByteBits; ++i) {
    crc = static_cast<uint8_t>((crc & 0x80u) != 0 ? crc << 1 ^ kCrcPolynomial : crc << 1);
  }
  return crc;
}

struct Refusal {
  uint8_t code;
  uint32_t cls;
  uint32_t errorCls;
  std::string_view word;
};

constexpr std::array<Refusal, 3> kRefusals{{
    {0x1, N::kClassDefer, 0, "DEFER"},
    {0x2, N::kClassNonFatal, N::kClassErrorNonFatal, "NON_FATAL_ERROR"},
    {0x3, N::kClassFatal, N::kClassErrorFatal, "FATAL_ERROR"},
}};

}

void EspiTransaction::emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value) {
  if (setup_.out != nullptr) setup_.out->emit(begin, end, row, cls, value);
}

void EspiTransaction::text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words) {
  if (setup_.out != nullptr) setup_.out->text(begin, end, row, cls, words);
}

void EspiTransaction::field(uint32_t cls, uint64_t value, uint64_t end) {
  emit(fieldBegin_, end, N::kRowFields, cls, value);
}

void EspiTransaction::unknown(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  emit(fieldBegin_, end, N::kRowFields, cls, value);
  emit(begin, end, N::kRowErrors, cls, value);
  phase_ = Phase::done;
  disprove();
}

void EspiTransaction::clock(uint64_t begin, uint64_t end, uint8_t io) {
  if (phase_ == Phase::done) return;
  ++clocks_;
  lastClockBegin_ = begin;
  allHigh_ = allHigh_ && (io & setup_.lines) == setup_.lines;
  if (phase_ == Phase::turnAround) return turnAround(begin, end, io);
  if (phase_ == Phase::reset) return resetClock(io);
  if (bits_ == 0) byteBegin_ = begin;
  const bool fromTarget = setup_.width == 1 && phase_ == Phase::response;
  const uint32_t taken = (fromTarget ? io >> 1 : io) & ((1u << setup_.width) - 1);
  byte_ = byte_ << setup_.width | taken;
  bits_ += setup_.width;
  if (bits_ < kByteBits) return;
  const auto value = static_cast<uint8_t>(byte_);
  bits_ = 0;
  byte_ = 0;
  byte(byteBegin_, end, value);
}

void EspiTransaction::byte(uint64_t begin, uint64_t end, uint8_t value) {
  if (next_ >= steps_.size()) return;
  const EspiStep step = steps_[next_];
  if (step.field == EspiField::response) return responseByte(begin, end, value);
  if (taken_ == 0) {
    fieldBegin_ = begin;
    value_ = 0;
  }
  const bool leastFirst = step.field == EspiField::registerValue || step.field == EspiField::status;
  value_ = leastFirst ? value_ | uint64_t{value} << (kByteBits * taken_) : value_ << kByteBits | value;
  if (step.field != EspiField::crc) crc_ = crcWith(crc_, value);
  if (++taken_ < step.bytes) return;
  taken_ = 0;
  ++next_;
  finishField(step.field, end);
}

void EspiTransaction::finishField(EspiField done, uint64_t end) {
  const auto low = static_cast<uint32_t>(value_);
  switch (done) {
    case EspiField::opcode: return opcodeRead(end);
    case EspiField::address: {
      address_ = value_;
      const bool io = command_.sent == EspiContent::ioAddress || command_.sent == EspiContent::ioWrite;
      field(io ? N::kClassAddress16 : N::kClassAddress32, value_, end);
      parts_.push_back(std::format("0x{:0{}X}", value_, io ? 4 : 8));
      return;
    }
    case EspiField::registerAddress:
      address_ = value_;
      field(N::kClassRegisterAddress, value_, end);
      parts_.push_back(std::format("0x{:04X} {}", value_, espiRegisterOf(static_cast<uint16_t>(value_)).name));
      return;
    case EspiField::registerValue: return registerRead(end);
    case EspiField::data: return shortDataRead(end);
    case EspiField::cycleType: return cycleTypeRead(end);
    case EspiField::tag:
      packet_->tag = low >> 4;
      packet_->length = low & 0xFu;
      return field(N::kClassTag, packet_->tag, end);
    case EspiField::length: return lengthRead(end);
    case EspiField::packetAddress32:
      packet_->address = value_;
      return field(N::kClassAddress32, value_, end);
    case EspiField::packetAddress64:
      packet_->address = value_;
      return field(N::kClassAddress64, value_, end);
    case EspiField::packetData:
      packet_->data.push_back(static_cast<uint8_t>(value_));
      return field(N::kClassData, value_, end);
    case EspiField::messageCode:
      packet_->code = static_cast<uint8_t>(value_);
      return field(N::kClassMessageCode, value_, end);
    case EspiField::messageBytes:
      packet_->specific = low;
      return field(N::kClassMessageBytes, value_, end);
    case EspiField::wireCount: {
      const uint32_t count = (low & kCountBits) + 1;
      field(N::kClassWireCount, count, end);
      std::vector<EspiStep> groups;
      for (uint32_t i = 0; i < count; ++i) {
        groups.push_back({EspiField::wireIndex, 1});
        groups.push_back({EspiField::wireData, 1});
      }
      return insertNext(groups);
    }
    case EspiField::wireIndex:
      wireIndex_ = static_cast<uint8_t>(value_);
      wireBegin_ = fieldBegin_;
      return field(N::kClassWireIndex, value_, end);
    case EspiField::wireData: return wireDataRead(end);
    case EspiField::status: return statusRead(end);
    case EspiField::crc: return crcRead(end);
    case EspiField::response: return;
  }
}

void EspiTransaction::insertNext(const std::vector<EspiStep>& steps) {
  steps_.insert(steps_.begin() + static_cast<std::ptrdiff_t>(next_), steps.begin(), steps.end());
}

void EspiTransaction::expectPacket(EspiContent content) {
  content_ = content;
  insertNext({{EspiField::cycleType, 1}});
}

void EspiTransaction::opcodeRead(uint64_t end) {
  opcode_ = static_cast<uint8_t>(value_);
  const auto command = espiCommandOf(opcode_);
  if (!command) {
    suspect_ = true;
    return unknown(fieldBegin_, end, N::kClassUnknownCommand, opcode_);
  }
  command_ = *command;
  field(N::kClassCommand + command_.index, command_.bytes, end);
  if (command_.reset) return resetRead(end);
  expectSent(command_.sent);
}

void EspiTransaction::expectSent(EspiContent content) {
  insertNext({{EspiField::crc, 1}});
  switch (content) {
    case EspiContent::posted:
    case EspiContent::nonPosted:
    case EspiContent::completion:
    case EspiContent::oob:
    case EspiContent::flash: return expectPacket(content);
    case EspiContent::wires: return insertNext({{EspiField::wireCount, 1}});
    case EspiContent::registerAddress: return insertNext({{EspiField::registerAddress, 2}});
    case EspiContent::registerWrite:
      return insertNext({{EspiField::registerAddress, 2}, {EspiField::registerValue, 4}});
    case EspiContent::ioAddress: return insertNext({{EspiField::address, 2}});
    case EspiContent::memoryAddress: return insertNext({{EspiField::address, 4}});
    case EspiContent::ioWrite:
    case EspiContent::memoryWrite: {
      std::vector<EspiStep> steps{{EspiField::address, content == EspiContent::ioWrite ? 2u : 4u}};
      steps.insert(steps.end(), command_.bytes, {EspiField::data, 1});
      return insertNext(steps);
    }
    default: return;
  }
}

void EspiTransaction::resetRead(uint64_t end) {
  settings_ = {.width = 1, .crcOn = false, .alertOnPin = false};
  tell(end);
  phase_ = Phase::reset;
  resetClock(allHigh_ ? setup_.lines : 0);
}

void EspiTransaction::resetClock(uint8_t io) {
  if ((io & setup_.lines) != setup_.lines) return disprove();
  if (clocks_ >= kResetClocks && proof_ == EspiProof::open) proof_ = EspiProof::proven;
}

void EspiTransaction::turnAround(uint64_t begin, uint64_t end, uint8_t io) {
  if (++turnClocks_ == 1) {
    turnBegin_ = begin;
    if ((io & setup_.lines) != setup_.lines) {
      disprove();
    } else if (proof_ == EspiProof::open) {
      proof_ = EspiProof::proven;
    }
  }
  if (turnClocks_ < kTurnAroundClocks) return;
  emit(turnBegin_, end, N::kRowFields, N::kClassTar, 0);
  phase_ = Phase::response;
  steps_ = {{EspiField::response, 1}};
  next_ = 0;
  crc_ = 0;
}

void EspiTransaction::responseByte(uint64_t begin, uint64_t end, uint8_t value) {
  if ((value & kWaitStateBits) == kWaitState) {
    if (waits_++ == 0) waitBegin_ = begin;
    return;
  }
  fieldBegin_ = waits_ != 0 ? waitBegin_ : begin;
  if (value == kNoResponse) {
    field(N::kClassNoResponse, waits_, end);
    emit(begin, end, N::kRowErrors, N::kClassErrorNoResponse, opcode_);
    parts_.emplace_back("no response");
    tell(end);
    phase_ = Phase::done;
    return;
  }
  ++next_;
  insertNext({{EspiField::status, 2}, {EspiField::crc, 1}});
  crc_ = crcWith(crc_, value);
  const uint8_t code = value & 0x0Fu;
  if (code == kAccept) return accepted(value, end);
  for (const Refusal& refusal : kRefusals) {
    if (refusal.code != code) continue;
    field(refusal.cls, waits_, end);
    if (refusal.errorCls != 0) emit(begin, end, N::kRowErrors, refusal.errorCls, opcode_);
    parts_.emplace_back(refusal.word);
    return;
  }
  unknown(begin, end, N::kClassUnknownResponse, value);
}

void EspiTransaction::accepted(uint8_t response, uint64_t end) {
  field(N::kClassAccept, waits_, end);
  settings_ = written_;
  constexpr uint32_t kModifierShift = 6;
  constexpr uint32_t kVirtualWireModifier = 2;
  const uint32_t modifier = response >> kModifierShift;
  switch (command_.answered) {
    case EspiContent::posted:
    case EspiContent::nonPosted:
    case EspiContent::completion:
    case EspiContent::oob:
    case EspiContent::flash: return expectPacket(command_.answered);
    case EspiContent::wires: return insertNext({{EspiField::wireCount, 1}});
    case EspiContent::registerValue: return insertNext({{EspiField::registerValue, 4}});
    case EspiContent::data: return insertNext(std::vector<EspiStep>(command_.bytes, {EspiField::data, 1}));
    case EspiContent::status:
      if (modifier == 0) return;
      if (modifier == kVirtualWireModifier) return insertNext({{EspiField::wireCount, 1}});
      return expectPacket(EspiContent::completion);
    default: return;
  }
}

void EspiTransaction::cycleTypeRead(uint64_t end) {
  const auto type = static_cast<uint8_t>(value_);
  const auto cls = espiCycleClass(content_, type);
  if (!cls) return unknown(fieldBegin_, end, N::kClassUnknownCycleType, type);
  packet_ = EspiPacket{.cls = *cls, .type = type};
  field(*cls, type, end);
  insertNext({{EspiField::tag, 1}, {EspiField::length, 1}});
}

void EspiTransaction::lengthRead(uint64_t end) {
  packet_->length = packet_->length << kByteBits | static_cast<uint32_t>(value_);
  field(N::kClassLength, packet_->length, end);
  insertNext(espiStepsAfterLength(*packet_));
}

void EspiTransaction::shortDataRead(uint64_t end) {
  const auto value = static_cast<uint8_t>(value_);
  data_.push_back(value);
  field(N::kClassData, value, end);
  if (command_.sent == EspiContent::ioWrite && address_ == kPostPort && data_.size() == 1) {
    emit(fieldBegin_, end, N::kRowPost, N::kClassPostCode, value);
  }
  if (data_.size() == command_.bytes) parts_.back() += " = " + espiHexBytes(data_);
}

void EspiTransaction::registerRead(uint64_t end) {
  const auto value = static_cast<uint32_t>(value_);
  const EspiRegister known = espiRegisterOf(static_cast<uint16_t>(address_));
  field(known.cls, value, end);
  parts_.back() += std::format(" = 0x{:08X}", value);
  if (known.cls != N::kClassGeneral) return;
  const EspiGeneralCapabilities general = espiGeneralCapabilities(value);
  parts_.emplace_back(general.crcText);
  parts_.emplace_back(general.modeText);
  if (phase_ == Phase::command) {
    written_ = {.width = general.width, .crcOn = general.crcOn, .alertOnPin = general.alertOnPin};
  } else {
    settings_ = {.crcOn = general.crcOn, .alertOnPin = general.alertOnPin};
  }
}

void EspiTransaction::wireDataRead(uint64_t end) {
  const auto data = static_cast<uint8_t>(value_);
  field(N::kClassWireData, data, end);
  for (EspiWire& wire : espiWires(wireIndex_, data)) {
    emit(wireBegin_, end, N::kRowWires, wire.cls, wire.value);
    parts_.push_back(std::move(wire.text));
  }
}

void EspiTransaction::addPacketParts() {
  if (packet_) espiPacketParts(*packet_, command_.targetFlash, parts_);
  packet_.reset();
}

void EspiTransaction::statusRead(uint64_t end) {
  const auto status = static_cast<uint16_t>(value_);
  addPacketParts();
  field(N::kClassStatus, status, end);
  text(fieldBegin_, end, N::kRowStatus, N::kClassStatusWords, espiStatusWords(status));
  if (command_.answered == EspiContent::status) parts_.push_back(std::format("status 0x{:04X}", status));
}

void EspiTransaction::crcRead(uint64_t end) {
  const auto received = static_cast<uint8_t>(value_);
  const bool right = received == crc_;
  const bool ofCommand = phase_ == Phase::command;
  field(N::kClassCrc, received, end);
  if (setup_.crc != nullptr && setup_.crc->reports(ofCommand ? EspiSide::controller : EspiSide::target, right)) {
    emit(fieldBegin_, end, N::kRowErrors, ofCommand ? N::kClassWrongCommandCrc : N::kClassWrongResponseCrc, crc_);
    wrongCrc_ = true;
  }
  if (!ofCommand) {
    tell(end);
    phase_ = Phase::done;
    return;
  }
  addPacketParts();
  if (!right) {
    suspect_ = true;
    disprove();
  }
  phase_ = Phase::turnAround;
}

void EspiTransaction::tell(uint64_t end) {
  const uint32_t cls = N::kClassTransaction + command_.index;
  if (command_.reset) return emit(begin_, end, N::kRowTransactions, cls, 0);
  std::string joined;
  for (const std::string& part : parts_) joined += std::format("{}{}", joined.empty() ? "" : ", ", part);
  if (wrongCrc_) joined += std::format("{}wrong CRC", joined.empty() ? "" : ", ");
  if (joined.empty()) joined = "no valid wire";
  text(begin_, end, N::kRowTransactions, cls, joined);
}

void EspiTransaction::cut(uint64_t end) {
  if (clocks_ == 0 || phase_ == Phase::done || phase_ == Phase::reset) return;
  phase_ = Phase::done;
  emit(lastClockBegin_, end, N::kRowErrors, N::kClassTransactionCut, 0);
}

}
