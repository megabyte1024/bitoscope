/*
 * SPDX-License-Identifier: MIT
 */

#include "dali_frames.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>

#include "native_dali.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kBackwardBits = 8;
constexpr size_t kGearBits = 16;
constexpr size_t kDeviceBits = 24;

uint64_t samplesOf(uint64_t rateMilliHz, uint64_t microseconds) { return rateMilliHz * microseconds / 1'000'000'000; }

DaliClass gearAddressClass(uint8_t address) {
  if ((address & 0x80) == 0) return DaliClass::shortAddress;
  if ((address & 0xE0) == 0x80) return DaliClass::group;
  if ((address & 0xFE) == 0xFE) return DaliClass::broadcast;
  if ((address & 0xFE) == 0xFC) return DaliClass::unaddressed;
  const uint8_t top = address & 0xE0;
  return (address & 1) != 0 && (top == 0xA0 || top == 0xC0) ? DaliClass::specialAddress : DaliClass::addressByte;
}

uint64_t gearAddressValue(uint8_t address, DaliClass cls) {
  if (cls == DaliClass::shortAddress) return address >> 1;
  if (cls == DaliClass::group) return (address >> 1) & 0x0F;
  return address;
}

std::string statusWords(uint8_t status) {
  constexpr std::array<std::string_view, 8> words{"control gear failure", "lamp failure",
                                                  "lamp on",              "limit error",
                                                  "fade running",         "reset state",
                                                  "no short address",     "power failure"};
  std::string text;
  for (size_t i = 0; i < words.size(); ++i) {
    if ((status >> i & 1u) != 0) text += std::format("{}{}", text.empty() ? "" : ", ", words[i]);
  }
  return text.empty() ? "no flag set" : text;
}

}

DaliTimes::DaliTimes(uint64_t rateMilliHz)
    : shortestHalf(samplesOf(rateMilliHz, 250)),
      longestHalf(samplesOf(rateMilliHz, 600)),
      longestDouble(samplesOf(rateMilliHz, 1'100)),
      rest(samplesOf(rateMilliHz, 1'800)),
      answerWithin(samplesOf(rateMilliHz, 12'400)),
      powerDown(samplesOf(rateMilliHz, 45'000)),
      repeatWithin(samplesOf(rateMilliHz, 100'000)),
      lateness(samplesOf(rateMilliHz, 50'000)) {}

uint64_t DaliFrame::number(size_t first, size_t count) const {
  uint64_t value = 0;
  for (size_t i = first; i < first + count; ++i) value = value << 1 | (bits[i].value ? 1u : 0u);
  return value;
}

void DaliFrames::take(const DaliFrame& frame) {
  const size_t count = frame.dataBits();
  const uint64_t data = count <= kDeviceBits ? frame.number(1, count) : 0;
  std::optional<Repeat> first;
  if (repeat_) {
    if (repeat_->bits == count && repeat_->data == data) {
      first = std::move(repeat_);
      repeat_.reset();
    } else {
      notSentTwice(frame.begin());
    }
  }
  const std::optional<Query> query = query_;
  query_.reset();
  const std::optional<uint8_t> type = enabled_;
  showBits(frame);
  if (count == kBackwardBits) {
    answer(frame, query ? query->reads : DaliReads::nothing);
  } else if (count == kGearBits) {
    gearFrame(frame, type, first);
  } else if (count == kDeviceBits) {
    deviceFrame(frame, first);
  } else {
    command(frame, daliOtherFrame(count), false);
  }
}

void DaliFrames::showBits(const DaliFrame& frame) {
  if (frame.bits.empty()) return;
  for (const DaliBit& bit : frame.bits) {
    out_.emit(bit.begin, bit.end, NativeDali::kRowBits, static_cast<uint32_t>(DaliClass::bit), bit.value ? 1 : 0);
  }
  field(frame, 0, 1, DaliClass::start, 0);
}

void DaliFrames::answer(const DaliFrame& frame, DaliReads reads) {
  const auto value = static_cast<uint8_t>(frame.number(1, kBackwardBits));
  field(frame, 1, kBackwardBits, DaliClass::answerByte, value);
  const auto say = [this, &frame](DaliClass cls, uint64_t number) {
    out_.emit(frame.begin(), frame.end(), NativeDali::kRowAnswers, static_cast<uint32_t>(cls), number);
  };
  if (reads == DaliReads::yesNo && value == 0xFF) {
    say(DaliClass::yes, 0);
  } else if (reads == DaliReads::status) {
    text(frame.begin(), frame.end(), NativeDali::kRowAnswers, static_cast<uint32_t>(DaliClass::status),
         statusWords(value));
  } else if (reads == DaliReads::level) {
    say(DaliClass::answeredLevel, value);
  } else if (reads == DaliReads::type) {
    say(DaliClass::deviceType, value);
  } else if (reads == DaliReads::shortAddress && (value & 0x81) == 1) {
    say(DaliClass::answeredShortAddress, value >> 1);
  } else {
    say(DaliClass::value, value);
  }
}

void DaliFrames::gearFrame(const DaliFrame& frame, std::optional<uint8_t> type, const std::optional<Repeat>& first) {
  const auto address = static_cast<uint8_t>(frame.number(1, 8));
  const auto data = static_cast<uint8_t>(frame.number(9, 8));
  const DaliClass cls = gearAddressClass(address);
  field(frame, 1, 8, cls, gearAddressValue(address, cls));
  const bool isLevel = (address & 1) == 0 && cls != DaliClass::addressByte;
  const bool isData = cls == DaliClass::specialAddress || cls == DaliClass::addressByte;
  field(frame, 9, 8, isLevel ? DaliClass::level : isData ? DaliClass::data : DaliClass::opcode, data);
  command(frame, first ? first->said : daliGearCommand(address, data, type), first.has_value());
}

void DaliFrames::deviceFrame(const DaliFrame& frame, const std::optional<Repeat>& first) {
  const auto address = static_cast<uint8_t>(frame.number(1, 8));
  const auto instance = static_cast<uint8_t>(frame.number(9, 8));
  const auto opcode = static_cast<uint8_t>(frame.number(17, 8));
  if ((address & 1) == 0) {
    eventFrame(frame);
    return;
  }
  if (address == 0xC1) {
    field(frame, 1, 8, DaliClass::addressByte, address);
    field(frame, 9, 8, DaliClass::data, instance);
    field(frame, 17, 8, DaliClass::data, opcode);
  } else {
    if ((address & 0x80) == 0) {
      field(frame, 1, 8, DaliClass::shortAddress, address >> 1);
    } else if ((address & 0xC0) == 0x80) {
      field(frame, 1, 8, DaliClass::deviceGroup, (address >> 1) & 0x1F);
    } else if (address == 0xFF) {
      field(frame, 1, 8, DaliClass::broadcast, 0);
    } else if (address == 0xFD) {
      field(frame, 1, 8, DaliClass::unaddressed, 0);
    } else {
      field(frame, 1, 8, DaliClass::addressByte, address);
    }
    field(frame, 9, 8, instance <= 0x1F ? DaliClass::instance : DaliClass::instanceByte, instance);
    field(frame, 17, 8, DaliClass::opcode, opcode);
  }
  command(frame, first ? first->said : daliDeviceCommand(address, instance, opcode), first.has_value());
}

void DaliFrames::eventFrame(const DaliFrame& frame) {
  const uint64_t value = frame.number(1, kDeviceBits);
  const bool isGrouped = (value >> 23 & 1) != 0;
  const bool isInstanceGroup = isGrouped && (value >> 22 & 1) != 0;
  const bool second = (value >> 15 & 1) != 0;
  const uint64_t source = value >> 17 & (isGrouped ? 0x1F : 0x3F);
  const uint64_t origin = value >> 10 & 0x1F;
  const uint64_t info = value & 0x3FF;
  DaliClass sourceClass = DaliClass::shortAddress;
  std::string_view sourceName = "short address";
  if (isInstanceGroup) {
    sourceClass = DaliClass::instanceGroup;
    sourceName = "instance group";
  } else if (isGrouped) {
    sourceClass = second ? DaliClass::instanceType : DaliClass::deviceGroup;
    sourceName = second ? "instance type" : "device group";
  }
  field(frame, 1, 8, sourceClass, source);
  DaliSaid said{.cls = static_cast<uint32_t>(DaliClass::event)};
  if (isInstanceGroup && second) {
    said.cls = static_cast<uint32_t>(DaliClass::reservedEvent);
    said.text = std::format("0x{:06X}", value);
  } else {
    field(frame, 9, 6, second ? DaliClass::instance : DaliClass::instanceType, origin);
    field(frame, 15, 10, DaliClass::eventInfo, info);
    said.text = std::format("0x{:03X} from {} {}, {} {}", info, sourceName, source,
                            second ? "instance" : "instance type", origin);
  }
  command(frame, said, false);
}

void DaliFrames::command(const DaliFrame& frame, const DaliSaid& said, bool isRepeat) {
  if (said.cls == static_cast<uint32_t>(DaliClass::otherFrame)) {
    out_.emit(frame.begin(), frame.end(), NativeDali::kRowCommands, said.cls, said.number);
  } else if (said.text.empty()) {
    out_.emit(frame.begin(), frame.end(), NativeDali::kRowCommands, said.cls, 0);
  } else {
    text(frame.begin(), frame.end(), NativeDali::kRowCommands, said.cls, said.text);
  }
  enabled_ = said.enables;
  if (said.reads != DaliReads::nothing) query_ = Query{frame.end(), frame.lastRise + times_.answerWithin, said.reads};
  if (said.twice && !isRepeat) {
    // WHY: Capture that began within 100 ms before frame may have lost first of its two copies.
    const bool mayHaveCopyBeforeCapture = frame.begin() < times_.repeatWithin;
    repeat_ = Repeat{frame.end(), frame.number(1, frame.dataBits()), frame.dataBits(), said, mayHaveCopyBeforeCapture};
  }
}

void DaliFrames::notSentTwice(uint64_t end) {
  if (!repeat_->mayHaveCopyBeforeCapture) {
    text(repeat_->end, end, NativeDali::kRowErrors, static_cast<uint32_t>(DaliClass::notTwice), repeat_->said.name);
  }
  repeat_.reset();
}

void DaliFrames::field(const DaliFrame& frame, size_t first, size_t count, DaliClass cls, uint64_t value) {
  out_.emit(frame.bits[first].begin, frame.bits[first + count - 1].end, NativeDali::kRowFields,
            static_cast<uint32_t>(cls), value);
}

void DaliFrames::text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words) {
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(words.data()), words.size()));
}

void DaliFrames::error(uint64_t begin, uint64_t end, DaliClass cls) {
  out_.emit(begin, end, NativeDali::kRowErrors, static_cast<uint32_t>(cls), 0);
}

void DaliFrames::forget() {
  repeat_.reset();
  query_.reset();
  enabled_.reset();
}

void DaliFrames::wrongCode(uint64_t begin, uint64_t end) {
  forget();
  error(begin, end, DaliClass::wrongCode);
}

void DaliFrames::powerDown(uint64_t begin) {
  forget();
  error(begin, begin + times_.powerDown, DaliClass::powerDown);
}

void DaliFrames::tooLong(uint64_t begin, uint64_t end) {
  forget();
  error(begin, end, DaliClass::tooLong);
}

void DaliFrames::advance(uint64_t position) {
  if (query_ && position > query_->deadline) {
    out_.emit(query_->end, query_->deadline, NativeDali::kRowAnswers, static_cast<uint32_t>(DaliClass::noAnswer), 0);
    query_.reset();
  }
  if (repeat_ && position > repeat_->end + times_.repeatWithin) {
    notSentTwice(repeat_->end + times_.repeatWithin);
  }
}

uint64_t DaliFrames::oldestOpenAt(uint64_t oldest) const {
  if (query_) oldest = (std::min)(oldest, query_->end);
  if (repeat_) oldest = (std::min)(oldest, repeat_->end);
  return oldest;
}

}
