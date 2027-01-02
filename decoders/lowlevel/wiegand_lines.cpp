/*
 * SPDX-License-Identifier: MIT
 */

#include "wiegand_lines.h"

#include <algorithm>

#include "native_wiegand.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestPulseUs = 20;
constexpr uint64_t kLongestPulseUs = 200;
constexpr uint64_t kShortestDistanceUs = 200;
constexpr uint64_t kPauseUs = 25'000;
constexpr uint64_t kMostFieldedBits = 37;

uint64_t samplesBelow(uint64_t rateMilliHz, uint64_t microseconds) {
  return rateMilliHz * microseconds / 1'000'000'000;
}

uint64_t samplesAbove(uint64_t rateMilliHz, uint64_t microseconds) {
  return (rateMilliHz * microseconds + 999'999'999) / 1'000'000'000;
}

}

WiegandTimes::WiegandTimes(uint64_t rateMilliHz)
    : shortestPulse(samplesBelow(rateMilliHz, kShortestPulseUs)),
      longestPulse(samplesAbove(rateMilliHz, kLongestPulseUs)),
      shortestDistance(samplesBelow(rateMilliHz, kShortestDistanceUs)),
      pause(samplesAbove(rateMilliHz, kPauseUs)),
      lateness((kMostFieldedBits + 1) * pause + longestPulse) {}

void WiegandLines::change(uint64_t at, bool isLow0, bool isLow1) {
  advance(at);
  const std::array<bool, 2> now{isLow0, isLow1};
  for (uint32_t line = 0; line < 2; ++line) {
    if (isLow_[line] && !now[line]) rise(at, line);
  }
  for (uint32_t line = 0; line < 2; ++line) {
    if (!isLow_[line] && now[line]) fall(at, line);
  }
}

void WiegandLines::fall(uint64_t at, uint32_t line) {
  if (!isLow_[1 - line]) {
    if (lastEdge_ + times_.pause < at) {
      state_ = State::reading;
    } else if (state_ == State::reading && !message_.empty() && at - lastFall_ < times_.shortestDistance) {
      error(lastFall_, at, WiegandClass::pulsesTooClose);
    }
  } else if (state_ == State::reading) {
    bothSince_ = at;
    state_ = State::broken;
    message_.clear();
  }
  isLow_[line] = true;
  fall_[line] = at;
  lastFall_ = at;
  lastEdge_ = at;
}

void WiegandLines::rise(uint64_t at, uint32_t line) {
  isLow_[line] = false;
  lastEdge_ = at;
  if (bothSince_) {
    error(*bothSince_, at, WiegandClass::bothLow);
    bothSince_.reset();
  } else if (state_ == State::reading) {
    if (at - fall_[line] < times_.shortestPulse) {
      error(fall_[line], at, WiegandClass::pulseTooShort);
    } else {
      bit(fall_[line], at, line == 1);
    }
  }
}

void WiegandLines::bit(uint64_t begin, uint64_t end, bool value) {
  message_.push_back({begin, end, value});
  out_.emit(begin, end, NativeWiegand::kRowBits, static_cast<uint32_t>(value ? WiegandClass::one : WiegandClass::zero), 0);
  if (message_.size() > kMostBits) error(message_.front().begin, end, WiegandClass::noPause);
}

void WiegandLines::error(uint64_t begin, uint64_t end, WiegandClass cls) {
  out_.emit(begin, end, NativeWiegand::kRowErrors, static_cast<uint32_t>(cls), 0);
  state_ = State::broken;
  message_.clear();
}

void WiegandLines::advance(uint64_t position) {
  if (bothSince_) {
    if (*bothSince_ + times_.longestPulse < position) {
      error(*bothSince_, *bothSince_ + times_.longestPulse + 1, WiegandClass::bothLow);
      bothSince_.reset();
    }
  } else {
    for (uint32_t line = 0; line < 2; ++line) {
      if (isLow_[line] && state_ != State::broken && fall_[line] + times_.longestPulse < position) {
        error(fall_[line], fall_[line] + times_.longestPulse + 1, WiegandClass::pulseTooLong);
      }
    }
  }
  if (!message_.empty() && lastEdge_ + times_.pause < position) {
    messages_.take(message_);
    message_.clear();
  }
}

uint64_t WiegandLines::oldestOpenAt(uint64_t position) {
  advance(position);
  if (!message_.empty()) return message_.front().begin;
  if (bothSince_) return *bothSince_;
  uint64_t oldest = position;
  for (uint32_t line = 0; line < 2; ++line) {
    if (isLow_[line] && state_ != State::broken) oldest = (std::min)(oldest, fall_[line]);
  }
  return oldest;
}

}
