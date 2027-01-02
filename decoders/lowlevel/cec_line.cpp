/*
 * SPDX-License-Identifier: MIT
 */

#include "cec_line.h"

#include <algorithm>

#include "native_cec.h"

namespace bitoscope::decoders_lowlevel {

namespace {

uint64_t samplesBelow(uint64_t rateMilliHz, uint64_t microseconds) {
  return rateMilliHz * microseconds / 1'000'000'000;
}

uint64_t samplesAbove(uint64_t rateMilliHz, uint64_t microseconds) {
  return (rateMilliHz * microseconds + 999'999'999) / 1'000'000'000;
}

CecSpan spanOf(uint64_t rateMilliHz, uint64_t shortest, uint64_t longest) {
  return {samplesBelow(rateMilliHz, shortest), samplesAbove(rateMilliHz, longest)};
}

}

CecTimes::CecTimes(uint64_t rateMilliHz)
    : startLow(spanOf(rateMilliHz, 3'500, 3'900)),
      startPeriod(spanOf(rateMilliHz, 4'300, 4'700)),
      one(spanOf(rateMilliHz, 400, 800)),
      zero(spanOf(rateMilliHz, 1'300, 1'700)),
      period(spanOf(rateMilliHz, 2'050, 2'750)),
      notification(spanOf(rateMilliHz, 3'360, 3'840)),
      nominalPeriod(samplesBelow(rateMilliHz, 2'400)),
      startGivenUp(samplesBelow(rateMilliHz, 7'000)),
      retryWithin(samplesBelow(rateMilliHz, 12'000)),
      lateness(samplesAbove(rateMilliHz, 3'000)) {}

void CecLine::edge(uint64_t at, bool isHigh) {
  advance(at);
  isHigh_ = isHigh;
  if (isHigh) {
    rise(at);
  } else {
    fall(at);
  }
}

void CecLine::advance(uint64_t position) {
  if (state_ == State::startHigh && position - startFall_ > times_.startGivenUp) {
    state_ = State::idle;
  } else if (state_ == State::bitHigh && frames_.nextBitIsLast() && position >= fall_ + times_.nominalPeriod) {
    takeBit(fall_ + times_.nominalPeriod);
    state_ = State::idle;
  } else if (state_ == State::bitHigh && position - fall_ > times_.period.longest) {
    takeBit(fall_ + times_.nominalPeriod);
    frames_.cut();
    state_ = State::idle;
  } else if (state_ == State::bitLow && position - fall_ > times_.notification.longest) {
    breakOff(fall_, fall_ + times_.notification.longest, CecClass::wrongBitTime);
  } else if (state_ == State::earlyLow && position - earlyFall_ > times_.notification.longest) {
    breakOff(fall_, earlyFall_, CecClass::wrongBitTime);
  }
}

void CecLine::fall(uint64_t at) {
  if (state_ == State::startHigh) {
    startEnds(at);
  } else if (state_ == State::bitHigh) {
    bitEnds(at);
  } else {
    fall_ = at;
    hasFallen_ = true;
  }
}

void CecLine::startEnds(uint64_t at) {
  if (times_.startPeriod.holds(at - startFall_)) {
    out_.emit(startFall_, at, NativeCec::kRowBits, static_cast<uint32_t>(CecClass::start), 0);
    frames_.begin(startFall_);
    state_ = State::bitLow;
  } else {
    frames_.error(startFall_, at, CecClass::wrongBitTime);
    state_ = State::idle;
  }
  fall_ = at;
}

void CecLine::bitEnds(uint64_t at) {
  if (at - fall_ < times_.period.shortest) {
    earlyFall_ = at;
    state_ = State::earlyLow;
    return;
  }
  takeBit(at);
  state_ = frames_.isComplete() ? State::idle : State::bitLow;
  fall_ = at;
}

void CecLine::rise(uint64_t at) {
  switch (state_) {
    case State::idle:
      if (hasFallen_ && times_.startLow.holds(at - fall_)) {
        startFall_ = fall_;
        state_ = State::startHigh;
      }
      break;
    case State::bitLow: lowEnds(at); break;
    case State::earlyLow:
      if (times_.notification.holds(at - earlyFall_)) {
        breakOff(earlyFall_, at, CecClass::errorNotification);
      } else {
        breakOff(fall_, earlyFall_, CecClass::wrongBitTime);
      }
      break;
    default: break;
  }
}

void CecLine::lowEnds(uint64_t at) {
  const uint64_t low = at - fall_;
  if (times_.one.holds(low) || times_.zero.holds(low)) {
    value_ = times_.one.holds(low);
    state_ = State::bitHigh;
  } else {
    const bool isNotification = times_.notification.holds(low);
    breakOff(fall_, at, isNotification ? CecClass::errorNotification : CecClass::wrongBitTime);
  }
}

void CecLine::takeBit(uint64_t end) { frames_.bit(fall_, end, value_); }

void CecLine::breakOff(uint64_t begin, uint64_t end, CecClass cls) {
  frames_.error(begin, end, cls);
  frames_.fail();
  state_ = State::idle;
}

uint64_t CecLine::oldestOpenAt(uint64_t position) {
  advance(position);
  if (state_ == State::idle) {
    const bool mayBeStart = !isHigh_ && hasFallen_ && position - fall_ <= times_.startLow.longest;
    return mayBeStart ? fall_ : position;
  }
  return startFall_;
}

}
