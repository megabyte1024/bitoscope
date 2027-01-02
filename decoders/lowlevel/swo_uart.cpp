/*
 * SPDX-License-Identifier: MIT
 */

#include "swo_uart.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

void SwoUart::setBitTime(uint64_t samplesTimes65536) {
  bit_ = samplesTimes65536;
  sink_.bitTime(bit_);
}

void SwoUart::start(bool level) {
  level_ = level;
  state_ = level ? State::idle : State::waitsForHigh;
}

void SwoUart::edge(uint64_t at, bool level) {
  advance(at);
  level_ = level;
  if (state_ == State::waitsForHigh && level) {
    state_ = State::idle;
    sink_.rests(at);
  } else if (state_ == State::idle && !level) {
    held_.release(at);
    state_ = State::frame;
    begin_ = at;
    next_ = 0;
    value_ = 0;
  }
}

void SwoUart::advance(uint64_t position) {
  while (state_ == State::frame && pointOf(next_) < position) sample();
  held_.releaseIfOver(position);
}

void SwoUart::finish(uint64_t samples) {
  advance(samples);
  held_.release(samples);
}

uint64_t SwoUart::oldestOpen() const { return state_ == State::frame ? begin_ : held_.oldestOpen(); }

uint64_t SwoUart::restingUntil(uint64_t position) const {
  return state_ == State::idle && level_ ? (std::min)(position, held_.oldestOpen()) : 0;
}

uint64_t SwoUart::pointOf(uint32_t bit) const { return begin_ + swoWholeSamples((2 * bit + 1) * bit_ / 2); }

void SwoUart::sample() {
  const uint32_t bit = next_++;
  if (bit == 0) {
    if (level_) state_ = State::idle;
    return;
  }
  if (bit < kBitsOfFrame - 1) {
    value_ = static_cast<uint8_t>(value_ | (level_ ? 1u : 0u) << (bit - 1));
    return;
  }
  const uint64_t end = begin_ + swoWholeSamples(kBitsOfFrame * bit_);
  if (level_) {
    state_ = State::idle;
    held_.byte({begin_, end, value_});
  } else {
    state_ = State::waitsForHigh;
    held_.error(errorClass_, begin_, end);
  }
}

}
