/*
 * SPDX-License-Identifier: MIT
 */

#include "onewire_bus.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "native_onewire.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMilliHzOfOneSamplePerUs = 1'000'000'000;
constexpr uint32_t kBitsOfRomCode = 64;
constexpr uint32_t kBitsBeforeCrc = 56;

uint64_t samplesRoundedDown(uint64_t us, uint64_t rateMilliHz) { return us * rateMilliHz / kMilliHzOfOneSamplePerUs; }

uint64_t samplesRoundedUp(uint64_t us, uint64_t rateMilliHz) {
  return (us * rateMilliHz + kMilliHzOfOneSamplePerUs - 1) / kMilliHzOfOneSamplePerUs;
}

bool crcIsRight(uint64_t romCode) {
  constexpr uint32_t kReflectedPolynomial = 0x8C;
  uint32_t crc = 0;
  for (uint32_t i = 0; i < kBitsOfRomCode; ++i) {
    const uint32_t feedback = (crc ^ static_cast<uint32_t>(romCode >> i)) & 1u;
    crc = (crc >> 1) ^ (feedback != 0 ? kReflectedPolynomial : 0u);
  }
  return crc == 0;
}

}

OneWireTiming::OneWireTiming(uint64_t sampleRateMilliHz) {
  const auto least = [&](uint64_t us) { return samplesRoundedDown(us, sampleRateMilliHz); };
  const auto most = [&](uint64_t us) { return samplesRoundedUp(us, sampleRateMilliHz); };
  standard = {.oneIsBelow = most(15),
              .longestZero = most(120),
              .shortestSlot = most(60),
              .shortestReset = least(480),
              .longestReset = UINT64_MAX,
              .presenceWindow = most(75),
              .longestPresence = most(300)};
  overdrive = {.oneIsBelow = most(2),
               .longestZero = most(16),
               .shortestSlot = most(6),
               .shortestReset = least(48),
               .longestReset = most(80),
               .presenceWindow = most(10),
               .longestPresence = most(32)};
  overdriveProof = least(1000);
  closerThanStandardSlots = least(50);
  overdriveReadable = sampleRateMilliHz >= kLowestOverdriveRateMilliHz;
}

void OneWireBus::start(bool level) {
  low_ = !level;
  fellAt_ = 0;
}

void OneWireBus::change(uint64_t at, bool level) {
  advance(at);
  low_ = !level;
  if (level) {
    rise({fellAt_, at});
    advance(at);
    return;
  }
  if (openSlot_) closeSlot(at);
  fellAt_ = at;
  fallSeen_ = true;
}

uint64_t OneWireBus::oldestOpenAt(uint64_t position) {
  advance(position);
  uint64_t oldest = UINT64_MAX;
  const auto isOpenFrom = [&oldest](uint64_t begin) { oldest = (std::min)(oldest, begin); };
  if (numCollected_ > 0) isOpenFrom(collected_[0].fall);
  if (low_) isOpenFrom(fellAt_);
  if (openSlot_) isOpenFrom(openSlot_->begin);
  if (phase_ == Phase::awaitPresence) isOpenFrom(reset_.rise);
  if (byteBits_ > 0) isOpenFrom(byteBegin_);
  if (romCodeIsOpen()) isOpenFrom(codeBegin_);
  return oldest;
}

void OneWireBus::finish(uint64_t end) {
  advance(end);
  if (openSlot_) closeSlot(end);
  if (low_ && end - fellAt_ >= timing_.standard.shortestReset) {
    out_.emit(fellAt_, end, NativeOneWire::kRowBus, NativeOneWire::kClassReset, 0);
  }
  endPacket(end, Cut::byCaptureEnd);
}

void OneWireBus::advance(uint64_t position) {
  if (numCollected_ > 0 && position - collected_[0].fall > timing_.overdriveProof) numCollected_ = 0;
  if (low_) {
    if (position - fellAt_ >= timing_.standard.shortestReset) endPacket(fellAt_, Cut::byReset);
    return;
  }
  if (openSlot_ && position >= openSlot_->end) closeSlot(openSlot_->end);
  const uint64_t answerBy = reset_.rise + speed_->presenceWindow;
  if (phase_ == Phase::awaitPresence && position >= answerBy) {
    out_.emit(reset_.rise, answerBy, NativeOneWire::kRowBus, NativeOneWire::kClassNoPresence, 0);
    beginPacket(0, answerBy);
  }
}

void OneWireBus::rise(const Low& low) {
  if (low.length() >= timing_.standard.shortestReset) {
    numCollected_ = 0;
    beginReset(low, timing_.standard);
    return;
  }
  if (!fallSeen_) return;
  if (phase_ == Phase::unknownSpeed) {
    collect(low);
  } else if (phase_ != Phase::tooFast) {
    take(low);
  }
}

void OneWireBus::take(const Low& low) {
  const uint64_t length = low.length();
  if (length >= speed_->shortestReset && length <= speed_->longestReset) {
    endPacket(low.fall, Cut::byReset);
    beginReset(low, *speed_);
    return;
  }
  const bool awaitsPresence = phase_ == Phase::awaitPresence;
  if (awaitsPresence && length < speed_->oneIsBelow) {
    emitError(low.fall, low.rise, NativeOneWire::kClassWrongLowTime);
    return;
  }
  if (length > (awaitsPresence ? speed_->longestPresence : speed_->longestZero)) {
    endPacket(low.fall, Cut::byWrongLow);
    emitError(low.fall, low.rise, NativeOneWire::kClassWrongLowTime);
    phase_ = Phase::unknownSpeed;
    return;
  }
  if (awaitsPresence) {
    out_.emit(low.fall, low.rise, NativeOneWire::kRowBus, NativeOneWire::kClassPresence, 0);
    beginPacket(1, low.rise);
    return;
  }
  openSlot_ = Slot{low.fall, (std::max)(low.rise, low.fall + speed_->shortestSlot), length < speed_->oneIsBelow};
}

void OneWireBus::collect(const Low& low) {
  const OneWireSpeed& fast = timing_.overdrive;
  const uint64_t length = low.length();
  if (length >= fast.shortestReset && length <= fast.longestReset) {
    collected_[0] = low;
    numCollected_ = 1;
    fastSlots_ = 0;
    return;
  }
  if (numCollected_ == 0) return;
  const Low& last = collected_[numCollected_ - 1];
  const bool mayBePresence = numCollected_ == 1 && low.fall < last.rise + fast.presenceWindow;
  const bool farFromLastSlot = fastSlots_ > 0 && low.fall - last.fall >= timing_.closerThanStandardSlots;
  const bool fits = mayBePresence ? length >= fast.oneIsBelow && length <= fast.longestPresence
                                  : length <= fast.longestZero && !farFromLastSlot;
  if (!fits) {
    numCollected_ = 0;
    return;
  }
  collected_[numCollected_++] = low;
  if (!mayBePresence && ++fastSlots_ == kSlotsOfProof) replayCollected();
}

void OneWireBus::replayCollected() {
  const size_t count = std::exchange(numCollected_, 0);
  if (!timing_.overdriveReadable) {
    emitError(collected_[0].fall, collected_[0].rise, NativeOneWire::kClassRateTooLow);
    phase_ = Phase::tooFast;
    return;
  }
  beginReset(collected_[0], timing_.overdrive);
  for (size_t i = 1; i < count; ++i) {
    advance(collected_[i].fall);
    if (openSlot_) closeSlot(collected_[i].fall);
    take(collected_[i]);
  }
}

void OneWireBus::beginReset(const Low& low, const OneWireSpeed& speed) {
  out_.emit(low.fall, low.rise, NativeOneWire::kRowBus, NativeOneWire::kClassReset, 0);
  reset_ = low;
  resetFallSeen_ = fallSeen_;
  speed_ = &speed;
  phase_ = Phase::awaitPresence;
}

void OneWireBus::beginPacket(uint64_t presence, uint64_t end) {
  transfers_.put(reset_.fall, end, plugin::kItemBegin, presence, resetFallSeen_ ? 0u : plugin::kItemDamaged);
  phase_ = Phase::slots;
  part_ = Part::command;
  packetOpen_ = true;
}

void OneWireBus::endPacket(uint64_t at, Cut cut) {
  if (!std::exchange(packetOpen_, false)) return;
  const bool romCodeOpen = romCodeIsOpen();
  if (romCodeOpen) {
    emitError(codeBegin_, at, NativeOneWire::kClassIncompleteRomCode);
  } else if (byteBits_ > 0) {
    emitError(byteBegin_, at, NativeOneWire::kClassIncompleteByte);
  }
  const bool romPartOpen = part_ == Part::romCode || (part_ == Part::search && !nobodyAnswered_);
  const bool broken = cut != Cut::byReset || romPartOpen || part_ == Part::unknownCommand || byteBits_ > 0;
  const uint64_t boundary = cut == Cut::byCaptureEnd ? at - 1 : at;
  transfers_.put(boundary, boundary + 1, plugin::kItemBoundary, 0, broken ? plugin::kItemDamaged : 0u);
  part_ = Part::command;
  byteBits_ = 0;
}

void OneWireBus::closeSlot(uint64_t end) {
  const Slot slot{openSlot_->begin, end, openSlot_->bit};
  openSlot_.reset();
  out_.emit(slot.begin, slot.end, NativeOneWire::kRowBits, NativeOneWire::kClassBit, slot.bit ? 1 : 0);
  if (part_ == Part::search) {
    takeSearchBit(slot);
  } else {
    takeByteBit(slot);
  }
}

void OneWireBus::takeByteBit(const Slot& slot) {
  if (byteBits_ == 0) {
    byteBegin_ = slot.begin;
    byte_ = 0;
  }
  byte_ |= (slot.bit ? 1u : 0u) << byteBits_;
  if (part_ == Part::romCode) addToRomCode(slot);
  if (++byteBits_ < 8) return;
  byteBits_ = 0;
  out_.emit(byteBegin_, slot.end, NativeOneWire::kRowBytes, NativeOneWire::kClassByte, byte_);
  if (part_ == Part::command) {
    romCommand(byte_, slot.end);
  } else if (part_ == Part::data) {
    transfers_.put(byteBegin_, slot.end, plugin::kItemData, byte_);
  } else if (part_ == Part::romCode && codeBits_ == kBitsOfRomCode) {
    finishRomCode(slot.end);
  }
}

void OneWireBus::takeSearchBit(const Slot& slot) {
  switch (searchStep_) {
    case SearchStep::bit:
      searchStepsBegin_ = slot.begin;
      if (codeBits_ == 0) codeBegin_ = slot.begin;
      if (codeBits_ == kBitsBeforeCrc) crcBegin_ = slot.begin;
      bitWasOne_ = slot.bit;
      searchStep_ = SearchStep::complement;
      break;
    case SearchStep::complement:
      if (bitWasOne_ && slot.bit && !std::exchange(nobodyAnswered_, true)) {
        out_.emit(searchStepsBegin_, slot.end, NativeOneWire::kRowRom, NativeOneWire::kClassNoAnswer, 0);
      }
      searchStep_ = SearchStep::choice;
      break;
    case SearchStep::choice:
      searchStep_ = SearchStep::bit;
      code_ |= uint64_t{slot.bit} << codeBits_;
      if (++codeBits_ < kBitsOfRomCode) break;
      if (nobodyAnswered_) {
        part_ = Part::data;
      } else {
        finishRomCode(slot.end);
      }
      break;
  }
}

void OneWireBus::addToRomCode(const Slot& slot) {
  if (codeBits_ == 0) codeBegin_ = slot.begin;
  if (codeBits_ == kBitsBeforeCrc) crcBegin_ = slot.begin;
  code_ |= uint64_t{slot.bit} << codeBits_++;
}

void OneWireBus::romCommand(uint32_t command, uint64_t end) {
  struct Command {
    uint32_t value;
    uint32_t cls;
    Part next;
    bool overdrive = false;
  };
  static constexpr std::array<Command, 8> kCommands{{
      {0x33, NativeOneWire::kClassReadRom, Part::romCode},
      {0x55, NativeOneWire::kClassMatchRom, Part::romCode},
      {0xCC, NativeOneWire::kClassSkipRom, Part::data},
      {0xF0, NativeOneWire::kClassSearchRom, Part::search},
      {0xEC, NativeOneWire::kClassAlarmSearch, Part::search},
      {0xA5, NativeOneWire::kClassResume, Part::data},
      {0x3C, NativeOneWire::kClassOverdriveSkip, Part::data, true},
      {0x69, NativeOneWire::kClassOverdriveMatch, Part::romCode, true},
  }};
  codeBits_ = 0;
  code_ = 0;
  searchStep_ = SearchStep::bit;
  nobodyAnswered_ = false;
  const auto known = std::ranges::find(kCommands, command, &Command::value);
  if (known == kCommands.end()) {
    out_.emit(byteBegin_, end, NativeOneWire::kRowRom, NativeOneWire::kClassUnknownCommand, command);
    part_ = Part::unknownCommand;
    return;
  }
  out_.emit(byteBegin_, end, NativeOneWire::kRowRom, known->cls, 0);
  part_ = known->next;
  if (!known->overdrive) return;
  speed_ = &timing_.overdrive;
  if (timing_.overdriveReadable) return;
  emitError(byteBegin_, end, NativeOneWire::kClassRateTooLow);
  phase_ = Phase::tooFast;
  part_ = Part::unknownCommand;
}

void OneWireBus::finishRomCode(uint64_t end) {
  constexpr uint64_t kSerialNumber = 0xFFFF'FFFF'FFFF;
  const std::string text = std::format("{:02X}-{:012X}", code_ & 0xFF, (code_ >> 8) & kSerialNumber);
  out_.emitBytes(codeBegin_, end, NativeOneWire::kRowRom, NativeOneWire::kClassRomCode,
                 std::vector<uint8_t>(text.begin(), text.end()));
  if (!crcIsRight(code_)) emitError(crcBegin_, end, NativeOneWire::kClassWrongCrc);
  part_ = Part::data;
}

bool OneWireBus::romCodeIsOpen() const {
  if (part_ == Part::romCode) return codeBits_ > 0;
  return part_ == Part::search && !nobodyAnswered_ && (codeBits_ > 0 || searchStep_ != SearchStep::bit);
}

void OneWireBus::emitError(uint64_t begin, uint64_t end, uint32_t cls) {
  out_.emit(begin, end, NativeOneWire::kRowErrors, cls, 0);
}

}
