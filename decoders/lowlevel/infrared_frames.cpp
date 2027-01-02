/*
 * SPDX-License-Identifier: MIT
 */

#include "infrared_frames.h"

#include <algorithm>
#include <format>
#include <span>
#include <vector>

#include "native_infrared.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kBitsThatProveRc5 = 4;
constexpr size_t kTrailerBitOfRc6 = 4;
constexpr size_t kShortSirc = 12;
constexpr size_t kMiddleSirc = 15;
constexpr size_t kLongSirc = 20;
constexpr size_t kSircCommandBits = 7;
constexpr size_t kSircAddressBits = 5;

}

bool InfraredFrames::isProven() const { return protocol_ != Protocol::rc5 || count_ >= kBitsThatProveRc5; }

bool InfraredFrames::mayBeginRc5() const {
  const bool lineWasQuiet = mark_.begin - quietSince_ > timing_.longestSpaceInFrame;
  const bool mayBeSecondPulse = spaceBeforeMark_ <= timing_.rc5.ranges.back().most;
  return lineWasQuiet && !mayBeSecondPulse && timing_.rc5.count(mark_.length()) != 0;
}

size_t InfraredFrames::bitsOfFrame() const {
  switch (protocol_) {
    case Protocol::necRepeat: return 0;
    case Protocol::sirc: return count_ <= kShortSirc ? kShortSirc : count_ <= kMiddleSirc ? kMiddleSirc : kLongSirc;
    case Protocol::rc5: return 14;
    case Protocol::rc6: return 21;
    default: return 32;
  }
}

size_t InfraredFrames::unitsOfHalfBit() const {
  return protocol_ == Protocol::rc6 && count_ == kTrailerBitOfRc6 ? 2 : 1;
}

uint64_t InfraredFrames::longestQuiet() const {
  switch (protocol_) {
    case Protocol::sirc: return timing_.sircSpace.most;
    case Protocol::rc5: return timing_.rc5.ranges.back().most;
    case Protocol::rc6: return timing_.rc6.ranges.back().most;
    default: return timing_.longestBitSpace;
  }
}

void InfraredFrames::beginMark(uint64_t at) {
  advance(at);
  if (phase_ == Phase::leaderSpace) {
    judgeLeader(at);
  } else if (phase_ == Phase::frame) {
    takeSpace({lastMarkEnd_, at});
  }
  inMark_ = true;
  spaceBeforeMark_ = at - lastMarkEnd_;
  mark_ = {at, at};
}

void InfraredFrames::endMark(uint64_t at) {
  advance(at);
  inMark_ = false;
  mark_.end = at;
  lastMarkEnd_ = at;
  if (phase_ == Phase::frame) {
    takeMark();
  } else {
    judgeLoneMark();
  }
  if (mark_.length() >= timing_.shortestPulse) quietSince_ = at;
}

void InfraredFrames::advance(uint64_t position) {
  if (inMark_) {
    const bool isLeader = position - mark_.begin >= timing_.shortLeader.least;
    if (phase_ == Phase::frame && isLeader) breakOff();
    return;
  }
  const uint64_t quiet = position - lastMarkEnd_;
  if (phase_ == Phase::leaderSpace && quiet > timing_.longestSpaceInFrame) {
    fail(NativeInfrared::kClassUnknownPulse, mark_);
  } else if (phase_ == Phase::frame && quiet > longestQuiet()) {
    endFrame();
  }
}

uint64_t InfraredFrames::oldestOpen() const {
  if (phase_ != Phase::idle) return frameBegin_;
  return inMark_ ? mark_.begin : UINT64_MAX;
}

void InfraredFrames::judgeLoneMark() {
  const uint64_t length = mark_.length();
  if (timing_.shortLeader.holds(length) || timing_.samsungLeader.holds(length) || timing_.necLeader.holds(length)) {
    phase_ = Phase::leaderSpace;
    frameBegin_ = mark_.begin;
    return;
  }
  if (length >= timing_.shortLeader.least) {
    emitError(NativeInfrared::kClassUnknownPulse, mark_);
    return;
  }
  if (!mayBeginRc5()) return;
  beginFrame(Protocol::rc5, mark_.begin);
  unitsIntoBit_ = 1;
  bitBegin_ = mark_.begin;
  takeMark();
}

void InfraredFrames::judgeLeader(uint64_t nextMark) {
  const auto begin = [&](Protocol protocol, uint32_t cls) {
    out_.emit(mark_.begin, nextMark, NativeInfrared::kRowFields, cls, 0);
    beginFrame(protocol, mark_.begin);
  };
  const uint64_t space = nextMark - mark_.end;
  const uint64_t period = nextMark - mark_.begin;
  const bool isNecMark = timing_.necLeader.holds(mark_.length());
  if (timing_.shortLeader.holds(mark_.length())) {
    if (timing_.sircPeriod.holds(period) && timing_.sircSpace.holds(space)) {
      return begin(Protocol::sirc, NativeInfrared::kClassSirc);
    }
    if (timing_.rc6Period.holds(period) && timing_.rc6LeaderSpace.holds(space)) {
      return begin(Protocol::rc6, NativeInfrared::kClassRc6);
    }
  } else if (timing_.longLeaderSpace.holds(space)) {
    return isNecMark ? begin(Protocol::nec, NativeInfrared::kClassNec)
                     : begin(Protocol::samsung, NativeInfrared::kClassSamsung);
  } else if (isNecMark && timing_.repeatSpace.holds(space)) {
    return begin(Protocol::necRepeat, NativeInfrared::kClassNec);
  }
  fail(NativeInfrared::kClassUnknownPulse, mark_);
}

void InfraredFrames::beginFrame(Protocol protocol, uint64_t begin) {
  phase_ = Phase::frame;
  protocol_ = protocol;
  frameBegin_ = begin;
  count_ = 0;
  unitsIntoBit_ = 0;
  firstHalfIsMark_ = false;
}

void InfraredFrames::endFrame() {
  if (protocol_ == Protocol::sirc) {
    addBit(mark_, timing_.sircOne.holds(mark_.length()));
  } else if (isBiPhase()) {
    fillLastHalfBit();
    if (phase_ != Phase::frame) return;
  }
  if (count_ != bitsOfFrame()) {
    breakOff();
    return;
  }
  phase_ = Phase::idle;
  showFieldsOfSircEnd();
  showKey();
}

void InfraredFrames::breakOff() {
  const Pulse seen{frameBegin_, inMark_ ? mark_.begin : lastMarkEnd_};
  const size_t wanted = bitsOfFrame();
  if (count_ == wanted) {
    fail(NativeInfrared::kClassTooManyBits, seen);
    return;
  }
  if (isProven()) emitError(NativeInfrared::kClassIncompleteFrame, seen, count_ | uint64_t{wanted} << 32);
  phase_ = Phase::idle;
}

void InfraredFrames::fail(uint32_t errorClass, const Pulse& at) {
  if (phase_ != Phase::frame || isProven()) emitError(errorClass, at);
  phase_ = Phase::idle;
}

void InfraredFrames::takeMark() {
  const uint64_t length = mark_.length();
  if (isBiPhase()) {
    takeUnits(true, mark_);
    return;
  }
  const bool fits = protocol_ == Protocol::sirc ? timing_.sircZero.holds(length) || timing_.sircOne.holds(length)
                                                : timing_.distancePulse.holds(length);
  if (!fits) fail(NativeInfrared::kClassWrongPulse, mark_);
}

void InfraredFrames::takeSpace(const Pulse& space) {
  if (isBiPhase()) {
    takeUnits(false, space);
  } else if (protocol_ == Protocol::sirc) {
    takeSircSpace(space);
  } else {
    takeDistance({mark_.begin, space.end});
  }
}

void InfraredFrames::takeDistance(const Pulse& wholeBit) {
  const bool isOne = timing_.distanceOne.holds(wholeBit.length());
  if (count_ == bitsOfFrame()) {
    fail(NativeInfrared::kClassTooManyBits, {frameBegin_, wholeBit.end});
  } else if (!isOne && !timing_.distanceZero.holds(wholeBit.length())) {
    fail(NativeInfrared::kClassWrongPulse, wholeBit);
  } else {
    addBit(wholeBit, isOne);
  }
}

void InfraredFrames::takeSircSpace(const Pulse& space) {
  if (!timing_.sircSpace.holds(space.length())) {
    fail(NativeInfrared::kClassWrongPulse, space);
    return;
  }
  addBit({mark_.begin, space.end}, timing_.sircOne.holds(mark_.length()));
  if (count_ == kMiddleSirc) {
    showField(NativeInfrared::kClassAddress, kSircCommandBits, kSircAddressBits,
              lsbFirst(kSircCommandBits, kSircAddressBits));
  } else if (count_ == kLongSirc) {
    fail(NativeInfrared::kClassTooManyBits, {frameBegin_, space.end});
  }
}

void InfraredFrames::takeUnits(bool isMark, const Pulse& pulse) {
  const size_t units = protocol_ == Protocol::rc5 ? timing_.rc5.count(pulse.length()) : timing_.rc6.count(pulse.length());
  if (units == 0) fail(NativeInfrared::kClassWrongPulse, pulse);
  const auto edgeOf = [&](size_t unit) { return pulse.begin + pulse.length() * unit / units; };
  for (size_t i = 0; i < units && phase_ == Phase::frame; ++i) takeUnit(isMark, {edgeOf(i), edgeOf(i + 1)}, pulse);
}

void InfraredFrames::takeUnit(bool isMark, const Pulse& unit, const Pulse& pulse) {
  if (count_ == bitsOfFrame()) {
    fail(NativeInfrared::kClassTooManyBits, {frameBegin_, pulse.end});
    return;
  }
  const size_t half = unitsOfHalfBit();
  if (unitsIntoBit_ == 0) {
    firstHalfIsMark_ = isMark;
    bitBegin_ = unit.begin;
  } else if (isMark != (unitsIntoBit_ < half ? firstHalfIsMark_ : !firstHalfIsMark_)) {
    fail(NativeInfrared::kClassWrongPulse, pulse);
    return;
  }
  if (++unitsIntoBit_ < 2 * half) return;
  unitsIntoBit_ = 0;
  addBit({bitBegin_, unit.end}, firstHalfIsMark_ == (protocol_ == Protocol::rc6));
}

void InfraredFrames::fillLastHalfBit() {
  const size_t half = unitsOfHalfBit();
  if (!firstHalfIsMark_ || unitsIntoBit_ != half) return;
  const auto nominal = protocol_ == Protocol::rc5 ? std::span<const uint64_t>(timing_.rc5.nominal)
                                                  : std::span<const uint64_t>(timing_.rc6.nominal);
  const Pulse rest{lastMarkEnd_, lastMarkEnd_ + nominal[half - 1]};
  for (size_t i = 0; i < half; ++i) takeUnit(false, rest, rest);
}

void InfraredFrames::addBit(const Pulse& at, bool value) {
  bits_[count_++] = {at, value};
  if (!isProven()) return;
  if (protocol_ == Protocol::rc5 && count_ == kBitsThatProveRc5) {
    std::ranges::for_each(std::span(bits_).first(count_), [this](const Bit& bit) { showBit(bit); });
  } else {
    showBit(bits_[count_ - 1]);
  }
  showFieldsSoFar();
}

void InfraredFrames::showBit(const Bit& bit) {
  if (showBits_) out_.emit(bit.at.begin, bit.at.end, NativeInfrared::kRowBits, NativeInfrared::kClassBit, bit.value ? 1 : 0);
}

void InfraredFrames::showFieldsSoFar() {
  switch (protocol_) {
    case Protocol::nec:
    case Protocol::samsung:
      if (count_ == 16) {
        showField(hasShortAddress() ? NativeInfrared::kClassAddress : NativeInfrared::kClassLongAddress, 0, 16,
                  addressOfTwoBytes());
      } else if (count_ == 24) {
        showField(NativeInfrared::kClassCommand, 16, 8, lsbFirst(16, 8));
      } else if (count_ == 32) {
        showField(NativeInfrared::kClassInvertedCommand, 24, 8, lsbFirst(24, 8));
        const Pulse inverted{bits_[24].at.begin, bits_[31].at.end};
        if (!invertedCommandFits()) emitError(NativeInfrared::kClassInvertedByteWrong, inverted);
      }
      break;
    case Protocol::sirc:
      if (count_ == kSircCommandBits) {
        showField(NativeInfrared::kClassCommand, 0, kSircCommandBits, lsbFirst(0, kSircCommandBits));
      }
      break;
    case Protocol::rc5:
      if (count_ == kBitsThatProveRc5) {
        showField(NativeInfrared::kClassRc5, 0, 2, 0);
        showField(NativeInfrared::kClassToggle, 2, 1, msbFirst(2, 1));
      } else if (count_ == 8) {
        showField(NativeInfrared::kClassAddress, 3, 5, msbFirst(3, 5));
      } else if (count_ == 14) {
        showField(NativeInfrared::kClassCommand, 8, 6, rc5Command());
      }
      break;
    case Protocol::rc6:
      if (count_ == 4) {
        showField(NativeInfrared::kClassMode, 1, 3, msbFirst(1, 3));
        if (msbFirst(1, 3) != 0) phase_ = Phase::idle;
      } else if (count_ == 5) {
        showField(NativeInfrared::kClassToggle, 4, 1, msbFirst(4, 1));
      } else if (count_ == 13) {
        showField(NativeInfrared::kClassAddress, 5, 8, msbFirst(5, 8));
      } else if (count_ == 21) {
        showField(NativeInfrared::kClassCommand, 13, 8, msbFirst(13, 8));
      }
      break;
    case Protocol::necRepeat: break;
  }
}

void InfraredFrames::showFieldsOfSircEnd() {
  if (protocol_ != Protocol::sirc) return;
  if (count_ == kLongSirc) {
    showField(NativeInfrared::kClassExtension, kShortSirc, 8, lsbFirst(kShortSirc, 8));
  } else {
    showField(NativeInfrared::kClassAddress, kSircCommandBits, count_ - kSircCommandBits,
              lsbFirst(kSircCommandBits, count_ - kSircCommandBits));
  }
}

void InfraredFrames::showField(uint32_t cls, size_t firstBit, size_t bits, uint64_t value) {
  out_.emit(bits_[firstBit].at.begin, bits_[firstBit + bits - 1].at.end, NativeInfrared::kRowFields, cls, value);
}

void InfraredFrames::showKey() {
  const uint64_t end = count_ == 0 ? lastMarkEnd_ : (std::max)(lastMarkEnd_, bits_[count_ - 1].at.end);
  if (protocol_ == Protocol::necRepeat) {
    out_.emit(frameBegin_, end, NativeInfrared::kRowKeys, NativeInfrared::kClassRepeat, 0);
    return;
  }
  const bool isDistanceCoded = protocol_ == Protocol::nec || protocol_ == Protocol::samsung;
  if (isDistanceCoded && !invertedCommandFits()) return;
  const std::string text = keyText();
  out_.emitBytes(frameBegin_, end, NativeInfrared::kRowKeys, NativeInfrared::kClassKey,
                 std::vector<uint8_t>(text.begin(), text.end()));
}

void InfraredFrames::emitError(uint32_t cls, const Pulse& at, uint64_t value) {
  out_.emit(at.begin, at.end, NativeInfrared::kRowErrors, cls, value);
}

uint32_t InfraredFrames::lsbFirst(size_t firstBit, size_t bits) const {
  uint32_t value = 0;
  for (size_t i = bits; i > 0; --i) value = value << 1 | (bits_[firstBit + i - 1].value ? 1u : 0u);
  return value;
}

uint32_t InfraredFrames::msbFirst(size_t firstBit, size_t bits) const {
  uint32_t value = 0;
  for (size_t i = 0; i < bits; ++i) value = value << 1 | (bits_[firstBit + i].value ? 1u : 0u);
  return value;
}

bool InfraredFrames::hasShortAddress() const {
  const uint32_t expected = protocol_ == Protocol::nec ? lsbFirst(0, 8) ^ 0xFF : lsbFirst(0, 8);
  return lsbFirst(8, 8) == expected;
}

uint32_t InfraredFrames::addressOfTwoBytes() const {
  return hasShortAddress() ? lsbFirst(0, 8) : lsbFirst(0, 8) << 8 | lsbFirst(8, 8);
}

bool InfraredFrames::invertedCommandFits() const { return (lsbFirst(16, 8) ^ lsbFirst(24, 8)) == 0xFF; }

uint32_t InfraredFrames::rc5Command() const { return msbFirst(8, 6) | (bits_[1].value ? 0u : 64u); }

std::string InfraredFrames::keyText() const {
  const auto text = [](std::string_view protocol, uint32_t address, uint32_t command) {
    return std::format("{} address 0x{:02X}, command 0x{:02X}", protocol, address, command);
  };
  const auto toggle = [this](size_t bit) { return std::format(", toggle {}", bits_[bit].value ? 1 : 0); };
  switch (protocol_) {
    case Protocol::sirc: {
      const size_t addressBits = count_ == kMiddleSirc ? 8 : kSircAddressBits;
      const std::string key = text(std::format("SIRC-{}", count_), lsbFirst(kSircCommandBits, addressBits),
                                   lsbFirst(0, kSircCommandBits));
      return count_ == kLongSirc ? std::format("{}, extension 0x{:02X}", key, lsbFirst(kShortSirc, 8)) : key;
    }
    case Protocol::rc5: return text("RC-5", msbFirst(3, 5), rc5Command()) + toggle(2);
    case Protocol::rc6: return text("RC-6", msbFirst(5, 8), msbFirst(13, 8)) + toggle(kTrailerBitOfRc6);
    default:
      return std::format("{} address 0x{:0{}X}, command 0x{:02X}", protocol_ == Protocol::nec ? "NEC" : "Samsung",
                         addressOfTwoBytes(), hasShortAddress() ? 2 : 4, lsbFirst(16, 8));
  }
}

}
