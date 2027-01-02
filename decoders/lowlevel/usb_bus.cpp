/*
 * SPDX-License-Identifier: MIT
 */

#include "usb_bus.h"

#include <algorithm>

#include "native_usb.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using U = NativeUsb;

constexpr uint64_t kIdleBits = 8;
constexpr uint64_t kResetNanoseconds = 2'500;
constexpr uint64_t kSuspendMicroseconds = 3'000;
constexpr uint64_t kResumeMicroseconds = 1'000;
constexpr uint64_t kLongestShownMicroseconds = 100'000;
constexpr uint64_t kKeepAliveLeastNanoseconds = 670;
constexpr uint64_t kProvingLeastNanoseconds = 1'000;
constexpr uint64_t kProvingMostNanoseconds = 2'000;

bool atLeastNanoseconds(uint64_t samples, uint64_t nanoseconds, uint64_t rateMilliHz) {
  constexpr uint64_t kNanosecondsPerKilosecond = 1'000'000'000'000;
  return samples >= (nanoseconds * rateMilliHz + kNanosecondsPerKilosecond - 1) / kNanosecondsPerKilosecond;
}

}

uint64_t UsbBus::samplesOf(uint64_t bits, uint64_t bitsPerKilosecond) const {
  return bits * setup_.rateMilliHz / bitsPerKilosecond;
}

uint64_t UsbBus::samplesOfMicroseconds(uint64_t microseconds) const {
  return (microseconds * setup_.rateMilliHz + 999'999'999) / 1'000'000'000;
}

uint64_t UsbBus::artifactSamples(UsbState next) const {
  bool low = lowBus_.value_or(true);
  if (reader_.open() && reader_.rateKnown()) {
    low = reader_.lowRate();
  } else if (reader_.open() || isResume(next)) {
    // WHY: Speed of packet behind PRE is not known yet, and its lines may cross as slowly as at low speed.
    low = true;
  } else if (!lowBus_) {
    low = next != lines_.level();
  }
  return samplesOf(1, 2 * (low ? kUsbLowBitsPerKilosecond : kUsbFullBitsPerKilosecond));
}

void UsbBus::start(UsbState state) {
  lines_.start(state);
  if (usbDifferential(state)) level_ = state;
}

void UsbBus::mark(uint64_t begin, uint64_t end, uint32_t cls) { out_.emit(begin, end, U::kRowBus, cls, 0); }

void UsbBus::take(const std::optional<UsbPacket>& packet) {
  if (!packet) return;
  if (packet->pid == UsbPid::pre) afterPreamble_ = true;
  transactions_.packet(*packet);
}

void UsbBus::change(uint64_t at, UsbState state) {
  watchLevel(at);
  const UsbEvent event = lines_.change(at, state, artifactSamples(state));
  if (event.singleEnded) singleEnded(*event.singleEnded);
  if (event.transition) transition(*event.transition);
}

void UsbBus::transition(uint64_t at) {
  const UsbState next = usbOther(level_);
  closeLevel(at);
  if (reader_.open()) {
    take(reader_.transition(at));
  } else if (lowBus_) {
    beginPacket(at, next);
  } else {
    findSpeed(at, next);
  }
  level_ = next;
  levelSince_ = at;
  afterSe0_ = false;
  afterWideSe0_ = false;
  levelSaid_ = false;
}

void UsbBus::beginPacket(uint64_t at, UsbState state) {
  if (!isResume(state)) return;
  const uint64_t quiet = at - levelSince_;
  const bool sure = afterWideSe0_ || afterPreamble_ || quiet >= samplesOf(kIdleBits, kUsbLowBitsPerKilosecond);
  const uint64_t busBits = *lowBus_ ? kUsbLowBitsPerKilosecond : kUsbFullBitsPerKilosecond;
  // WHY: Edge inside packet that was not followed from its sync must not pass for start of one.
  if (!sure && !afterSe0_ && quiet < samplesOf(kIdleBits, busBits)) return;
  afterPreamble_ = false;
  reader_.start(at, *lowBus_, sure);
}

void UsbBus::findSpeed(uint64_t at, UsbState state) {
  const auto found = search_.edge(at, state, levelSince_, afterSe0_);
  if (!found) return;
  lowBus_ = found->lowBus;
  reader_.start(found->edges.front(), *lowBus_, true);
  for (size_t i = 1; i < found->edges.size(); ++i) take(reader_.transition(found->edges[i]));
  search_.clear();
}

void UsbBus::closeLevel(uint64_t at) {
  if (levelSaid_) return;
  const uint64_t held = at - levelSince_;
  const uint64_t suspend = samplesOfMicroseconds(kSuspendMicroseconds);
  if (isResume(level_) && held >= samplesOfMicroseconds(kResumeMicroseconds)) {
    mark(levelSince_, (std::min)(at, levelSince_ + samplesOfMicroseconds(kLongestShownMicroseconds)), U::kClassResume);
  } else if (isIdle(level_) && held >= suspend) {
    mark(levelSince_, levelSince_ + suspend, U::kClassSuspend);
  }
  levelSaid_ = true;
}

void UsbBus::watchLevel(uint64_t reached) {
  if (levelSaid_ || lines_.pending() || reached < levelSince_) return;
  const uint64_t held = reached - levelSince_;
  if (isIdle(level_)) {
    const uint64_t suspend = samplesOfMicroseconds(kSuspendMicroseconds);
    if (held < suspend) return;
    mark(levelSince_, levelSince_ + suspend, U::kClassSuspend);
  } else if (isResume(level_)) {
    const uint64_t longest = samplesOfMicroseconds(kLongestShownMicroseconds);
    if (held < longest) return;
    mark(levelSince_, levelSince_ + longest, U::kClassResume);
  } else {
    return;
  }
  levelSaid_ = true;
}

void UsbBus::singleEnded(const UsbSingleEnded& span) {
  if (span.before) closeLevel(span.begin);
  if (span.state == UsbState::se1) {
    const bool inPacket = reader_.open();
    reader_.abandon();
    // WHY: Outside packet SE1 this short is what lines of low speed packet, crossing slowly, look like.
    if (inPacket || span.end - span.begin > samplesOf(1, 2 * kUsbLowBitsPerKilosecond)) {
      singleEndedOne(span.begin, span.end);
    }
  } else if (atLeastNanoseconds(span.end - span.begin, kResetNanoseconds, setup_.rateMilliHz)) {
    busReset(span.begin, span.end);
  } else {
    shortSe0(span);
  }
  level_ = span.after;
  levelSince_ = span.end;
  afterSe0_ = span.state == UsbState::se0;
  afterWideSe0_ = afterSe0_ && span.end - span.begin > samplesOf(1, 2 * kUsbLowBitsPerKilosecond);
  levelSaid_ = false;
  saidSingleEnded_.reset();
}

void UsbBus::shortSe0(const UsbSingleEnded& span) {
  search_.clear();
  if (reader_.open()) {
    take(reader_.endOfPacket(span.begin, span.end, isIdle(span.after)));
    return;
  }
  if (!span.before || *span.before != span.after) return;
  const uint64_t width = span.end - span.begin;
  const uint64_t held = span.begin - levelSince_;
  if (held < samplesOf(kIdleBits, kUsbLowBitsPerKilosecond)) return;
  if (!lowBus_ && span.after == UsbState::minus &&
      atLeastNanoseconds(width, kProvingLeastNanoseconds, setup_.rateMilliHz) &&
      !atLeastNanoseconds(width, kProvingMostNanoseconds, setup_.rateMilliHz)) {
    lowBus_ = true;
  }
  if (lowBus_ == true && isIdle(span.after) &&
      atLeastNanoseconds(width, kKeepAliveLeastNanoseconds, setup_.rateMilliHz)) {
    mark(span.begin, span.end, U::kClassKeepAlive);
  }
}

void UsbBus::busReset(uint64_t begin, uint64_t end) {
  reader_.abandon();
  transactions_.reset();
  search_.clear();
  if (saidSingleEnded_ != begin) {
    mark(begin, (std::min)(end, begin + samplesOfMicroseconds(kLongestShownMicroseconds)), U::kClassReset);
    saidSingleEnded_ = begin;
  }
  // WHY: Device behind port may be another one after reset, so speed found in capture no longer holds.
  lowBus_ = setup_.lowBus;
}

void UsbBus::singleEndedOne(uint64_t begin, uint64_t end) {
  if (saidSingleEnded_ == begin) return;
  const uint64_t most = (kResetNanoseconds * setup_.rateMilliHz + 999'999'999'999) / 1'000'000'000'000;
  out_.emit(begin, (std::min)(end, begin + most), U::kRowErrors, U::kClassSe1, 0);
  saidSingleEnded_ = begin;
}

uint64_t UsbBus::oldestOpenAt(uint64_t position) {
  const uint64_t reached = lines_.reached(position);
  if (const auto& pending = lines_.pending()) {
    const uint64_t held = position - pending->begin;
    if (pending->before && held > samplesOf(1, 2 * kUsbLowBitsPerKilosecond)) closeLevel(pending->begin);
    if (pending->state == UsbState::se0 && held >= samplesOfMicroseconds(kLongestShownMicroseconds)) {
      busReset(pending->begin, position);
    } else if (pending->state == UsbState::se0 && atLeastNanoseconds(held, kResetNanoseconds, setup_.rateMilliHz)) {
      reader_.abandon();
      transactions_.reset();
    } else if (pending->state == UsbState::se1 && atLeastNanoseconds(held, kResetNanoseconds, setup_.rateMilliHz)) {
      reader_.abandon();
      singleEndedOne(pending->begin, position);
    }
  } else {
    watchLevel(position);
  }
  take(reader_.quietUntil(reached));
  if (!reader_.open()) transactions_.quietUntil(reached);

  uint64_t oldest = position;
  const auto holds = [&oldest](std::optional<uint64_t> begin) {
    if (begin) oldest = (std::min)(oldest, *begin);
  };
  if (reader_.open()) holds(reader_.begin());
  holds(transactions_.openBegin());
  if (const auto& pending = lines_.pending(); pending && saidSingleEnded_ != pending->begin) holds(pending->begin);
  if (!levelSaid_ && (isIdle(level_) || isResume(level_))) holds(levelSince_);
  if (!lowBus_) holds(search_.oldestBegin(position));
  return oldest;
}

void UsbBus::finish(uint64_t samples) {
  if (const auto pending = lines_.pending()) {
    const uint64_t held = samples - pending->begin;
    if (atLeastNanoseconds(held, kResetNanoseconds, setup_.rateMilliHz)) {
      if (pending->state == UsbState::se0) {
        busReset(pending->begin, samples);
      } else {
        singleEndedOne(pending->begin, samples);
      }
    }
  } else {
    closeLevel(samples);
  }
  take(reader_.quietUntil(lines_.reached(samples)));
  const uint64_t silentUpTo = reader_.open() ? reader_.begin() : lines_.reached(samples);
  reader_.cut(samples);
  transactions_.finish(silentUpTo);
}

}
