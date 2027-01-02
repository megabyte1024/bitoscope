/*
 * SPDX-License-Identifier: MIT
 */

#include "dali_line.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr size_t kMostBits = 33;

}

void DaliLine::edge(uint64_t at, bool isRest) {
  advance(at);
  if (isReading_) {
    read(at, isRest);
  } else if (!isRest && isRest_ && at - last_ >= times_.rest) {
    begin(at);
  }
  isRest_ = isRest;
  isDownTold_ = false;
  last_ = at;
}

void DaliLine::advance(uint64_t position) {
  if (isReading_ && isRest_ && position - last_ > times_.rest) endFrame();
  if (!isRest_ && !isDownTold_ && position - last_ >= times_.powerDown) {
    if (isReading_) breakOff(last_ + times_.powerDown);
    frames_.powerDown(last_);
    isDownTold_ = true;
  }
  if (!isReading_) frames_.advance(position);
}

void DaliLine::begin(uint64_t at) {
  isReading_ = true;
  atBoundary_ = true;
  frame_.bits.clear();
  begin_ = at;
  boundary_ = at;
}

uint32_t DaliLine::halvesIn(uint64_t samples) const {
  if (samples < times_.shortestHalf || samples > times_.longestDouble) return 0;
  return samples <= times_.longestHalf ? 1 : 2;
}

void DaliLine::read(uint64_t at, bool isRest) {
  const uint32_t halves = halvesIn(at - last_);
  if (halves == 0 || (atBoundary_ && halves == 2)) {
    const uint64_t from = last_;
    breakOff(at);
    frames_.wrongCode(from, at);
  } else if (atBoundary_ || halves == 2) {
    atBoundary_ = false;
    middle(at, isRest);
  } else {
    atBoundary_ = true;
    boundary_ = at;
  }
}

void DaliLine::middle(uint64_t at, bool value) {
  const uint64_t from = boundary_ ? *boundary_ : (middle_ + at) / 2;
  if (!frame_.bits.empty()) frame_.bits.back().end = from;
  middle_ = at;
  boundary_.reset();
  if (frame_.bits.size() == kMostBits) {
    frames_.showBits(frame_);
    isReading_ = false;
    frames_.tooLong(begin_, at);
    return;
  }
  frame_.bits.push_back({from, 0, value});
}

void DaliLine::endLastBit(uint64_t limit) {
  if (frame_.bits.empty()) return;
  const uint64_t end = boundary_ ? *boundary_ : middle_ + (middle_ - frame_.bits.back().begin);
  frame_.bits.back().end = (std::min)(end, limit);
}

void DaliLine::endFrame() {
  isReading_ = false;
  endLastBit(UINT64_MAX);
  if (frame_.bits.empty()) return;
  frame_.lastRise = last_;
  frames_.take(frame_);
}

void DaliLine::breakOff(uint64_t limit) {
  isReading_ = false;
  endLastBit(limit);
  frames_.showBits(frame_);
}

uint64_t DaliLine::oldestOpenAt(uint64_t position) {
  advance(position);
  uint64_t oldest = isReading_ ? begin_ : position;
  if (!isRest_ && !isDownTold_) oldest = (std::min)(oldest, last_);
  return frames_.oldestOpenAt(oldest);
}

void DaliLine::finish(uint64_t samples) {
  advance(samples);
  if (!isReading_) return;
  isReading_ = false;
  endLastBit(UINT64_MAX);
  while (!frame_.bits.empty() && frame_.bits.back().end > samples) frame_.bits.pop_back();
  frames_.showBits(frame_);
}

}
