/*
 * SPDX-License-Identifier: MIT
 */

#include "psi5_line.h"

#include <algorithm>

#include "native_psi5.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMostBits = 64;

Psi5Timing::Window windowOf(uint64_t sampleRateMilliHz, uint64_t shortestNs, uint64_t longestNs) {
  constexpr uint64_t kNanosecondsOfMilliHz = 1'000'000'000'000;
  const uint64_t least = sampleRateMilliHz * shortestNs / kNanosecondsOfMilliHz;
  const uint64_t most = (sampleRateMilliHz * longestNs + kNanosecondsOfMilliHz - 1) / kNanosecondsOfMilliHz;
  return {least > 0 ? least - 1 : 0, most + 1};
}

uint64_t minusOrZero(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }

}

Psi5Timing::Psi5Timing(const plugin::DecodeJob& job) {
  const auto bitRate = job.option("bit_rate");
  if (bitRate != "189000") slowRate = windowOf(job.sampleRateMilliHz, 7'040, 8'960);
  if (bitRate != "125000") fastRate = windowOf(job.sampleRateMilliHz, 4'656, 5'926);
  longestBit = (std::max)(slowRate.most, fastRate.most);
  quiet = longestBit * 5 / 4;
}

bool Psi5Timing::isBitTime(uint64_t samples) const {
  const auto holds = [samples](const Window& window) { return samples >= window.least && samples <= window.most; };
  return holds(slowRate) || holds(fastRate);
}

uint64_t Psi5Timing::lateSamples() const { return (kMostBits + 3) * longestBit; }

void Psi5Line::edge(uint64_t at, bool level) {
  advance(at);
  switch (state_) {
    case State::waitsForRest:
      if (at - last_ > timing_.quiet) beginFrame(at, level);
      break;
    case State::waitsForEdge:
      beginFrame(at, level);
      break;
    case State::startBits:
      startEdge(at);
      break;
    case State::reading:
      bitEdge(at, level);
      break;
  }
  last_ = at;
  level_ = level;
}

void Psi5Line::advance(uint64_t position) {
  if (state_ == State::startBits && position - last_ > timing_.quiet) {
    if (startEdges_ == 2) wrongStartBits(second_);
    state_ = State::waitsForEdge;
  } else if (state_ == State::reading && (position - last_) * intervals() > 2 * span()) {
    if (level_ == idle_) {
      endFrame();
      state_ = State::waitsForEdge;
    } else {
      wrongCode(last_ + 2 * span() / intervals());
    }
  }
}

void Psi5Line::beginFrame(uint64_t at, bool level) {
  state_ = State::startBits;
  first_ = at;
  idle_ = !level;
  startEdges_ = 1;
  shortGapFrom_.reset();
}

void Psi5Line::startEdge(uint64_t at) {
  if (startEdges_ == 1) {
    if (8 * (at - first_) > 5 * timing_.longestBit + 8) {
      wrongStartBits(at);
    } else {
      second_ = at;
      startEdges_ = 2;
    }
    return;
  }
  const uint64_t bit = at - first_;
  const uint64_t firstTwice = 2 * (second_ - first_);
  const uint64_t unequal = firstTwice > bit ? firstTwice - bit : bit - firstTwice;
  if (!timing_.isBitTime(bit) || 8 * unequal > bit + 16) {
    wrongStartBits(at);
    return;
  }
  state_ = State::reading;
  frame_ = {.halfBit = bit / 2,
            .previousEnd = previousEnd_,
            .bits = {0, 0},
            .middles = {first_, at},
            .slot = frames_.takeSlot()};
  if (shortGapFrom_) frames_.gapTooShort(*shortGapFrom_, (std::max)(*shortGapFrom_ + 1, frame_.begin()));
  lastWasMiddle_ = true;
}

void Psi5Line::wrongStartBits(uint64_t last) {
  (void)frames_.takeSlot();
  frames_.fail(first_, last, NativePsi5::kClassWrongStartBits);
  state_ = State::waitsForRest;
}

void Psi5Line::bitEdge(uint64_t at, bool level) {
  const uint64_t quarters = 4 * (at - last_) * intervals();
  if (quarters < span()) {
    wrongCode(at);
  } else if (quarters <= 3 * span()) {
    if (lastWasMiddle_) {
      lastWasMiddle_ = false;
    } else {
      addBit(at, level);
    }
  } else if (lastWasMiddle_ && quarters <= wholeBitAtMost()) {
    addBit(at, level);
  } else if (level_ == idle_) {
    endFrame();
    const bool isShort = isGapShort(at);
    beginFrame(at, level);
    if (isShort) shortGapFrom_ = previousEnd_;
  } else {
    wrongCode(at);
  }
}

uint64_t Psi5Line::wholeBitAtMost() const {
  // WHY: Bit time of one rounded bit may be one sample short, and next whole bit one sample long.
  return 5 * span() + 4 * intervals();
}

void Psi5Line::addBit(uint64_t at, bool level) {
  frame_.bits.push_back(level == idle_ ? 1 : 0);
  frame_.middles.push_back(at);
  lastWasMiddle_ = true;
  if (frame_.bits.size() <= kMostBits) return;
  frames_.bitsOnly(frame_, at);
  frames_.fail(frame_.begin(), at, NativePsi5::kClassFrameTooLong, frame_.bits.size());
  state_ = State::waitsForRest;
}

void Psi5Line::endFrame() {
  frames_.take(frame_);
  previousEnd_ = frame_.end();
}

bool Psi5Line::isGapShort(uint64_t nextEdge) const {
  return 8 * (nextEdge - frame_.middles.back()) * intervals() < 15 * span();
}

void Psi5Line::wrongCode(uint64_t end) {
  const uint64_t from = last_;
  frames_.bitsOnly(frame_, end);
  frames_.fail(from, (std::max)(end, from + 1), NativePsi5::kClassWrongManchester);
  state_ = State::waitsForRest;
}

uint64_t Psi5Line::oldestOpenAt(uint64_t position) {
  advance(position);
  const uint64_t longestHalf = timing_.longestBit / 2 + 1;
  uint64_t oldest = minusOrZero(position, longestHalf);
  if (state_ == State::startBits) {
    oldest = minusOrZero(first_, longestHalf);
    if (shortGapFrom_) oldest = (std::min)(oldest, *shortGapFrom_);
  }
  if (state_ == State::reading) oldest = frame_.begin();
  return (std::min)(oldest, frames_.oldestOpenAt(oldest));
}

void Psi5Line::finish(uint64_t samples) {
  advance(samples);
  if (state_ != State::reading) return;
  const uint64_t quarters = 4 * (samples - last_) * intervals();
  if (level_ == idle_ && quarters > (lastWasMiddle_ ? wholeBitAtMost() : 3 * span())) {
    endFrame();
    return;
  }
  while (!frame_.bits.empty() && frame_.endOf(frame_.bits.size() - 1) > samples) {
    frame_.bits.pop_back();
    frame_.middles.pop_back();
  }
  frames_.bitsOnly(frame_, samples);
  frames_.cutAtEnd(samples);
}

}
