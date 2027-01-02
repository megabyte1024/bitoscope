/*
 * SPDX-License-Identifier: MIT
 */

#include "ws2812_frame.h"

#include <algorithm>
#include <format>
#include <span>
#include <string>

#include "numbers_as_text.h"
#include "ws2812_classes.h"

namespace bitoscope::decoders_lowlevel {

bool Ws2812Frame::speedIsSlow() {
  if (count_ < 2) return slow_;
  bool slow = true;
  for (size_t i = 0; i + 1 < count_; ++i) slow = slow && pulses_[i + 1].rise - pulses_[i].rise >= lengths_.slowPeriod;
  return slow;
}

uint64_t Ws2812Frame::wholeLedEndsBy() const {
  const Ws2812Pulse& last = pulses_[count_ - 1];
  return (std::max)(last.fall, last.rise + lengths_.bitSlow);
}

uint64_t Ws2812Frame::bitEnd(size_t i, uint64_t nextRise, uint64_t samples) const {
  const uint64_t next = i + 1 < count_ ? pulses_[i + 1].rise : nextRise;
  const uint64_t end = (std::max)(pulses_[i].fall, (std::min)(pulses_[i].rise + bitLength(), next));
  return (std::min)(end, samples);
}

uint64_t Ws2812Frame::emitBits(uint64_t nextRise, uint64_t samples) {
  slow_ = speedIsSlow();
  const uint64_t one = slow_ ? lengths_.oneSlow : lengths_.oneFast;
  word_ = 0;
  for (size_t i = 0; i < count_; ++i) {
    const bool value = pulses_[i].fall - pulses_[i].rise > one;
    word_ = word_ << 1 | (value ? 1u : 0u);
    lastEnd_ = bitEnd(i, nextRise, samples);
    out_.emit(pulses_[i].rise, lastEnd_, ws2812::kRowBits, ws2812::kClassBit, value ? 1 : 0);
  }
  return lastEnd_;
}

void Ws2812Frame::emitColor() {
  constexpr std::string_view kShownOrder = "rgbw";
  uint64_t color = 0;
  for (size_t shown = 0; shown < order_.size(); ++shown) {
    const size_t sent = order_.find(kShownOrder[shown]);
    const uint64_t byte = word_ >> (8 * (order_.size() - 1 - sent)) & 0xFFu;
    color = color << 8 | byte;
  }
  ++leds_;
  if (leds_ <= ws2812::kNumberedLeds) {
    const uint32_t cls = ws2812::ledClass(static_cast<uint32_t>(leds_), order_.size() == 4);
    out_.emit(pulses_[0].rise, lastEnd_, ws2812::kRowColors, cls, color);
    return;
  }
  const std::string text = std::format("{}, 0x{:0{}X}", display_text::withThousands(leds_), color, 2 * order_.size());
  out_.emitBytes(pulses_[0].rise, lastEnd_, ws2812::kRowColors, ws2812::kClassLaterLed,
                 std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

void Ws2812Frame::endLed(uint64_t nextRise, uint64_t samples) {
  emitBits(nextRise, samples);
  emitColor();
  count_ = 0;
}

void Ws2812Frame::discard(uint64_t samples) {
  emitBits(kNotKnown, samples);
  forget();
}

void Ws2812Frame::latch(uint64_t fall, uint64_t reset) {
  const size_t left = count_;
  if (left > 0) {
    const uint64_t begin = pulses_[0].rise;
    emitBits(kNotKnown, fall + reset);
    out_.emit(begin, lastEnd_, ws2812::kRowErrors, ws2812::kClassLeftover, left);
  }
  if (leds_ > 0) out_.emit(lastEnd_, fall + reset, ws2812::kRowFrames, ws2812::kClassLeds, leds_);
  forget();
}

void Ws2812Frame::cut(uint64_t pulseRise, uint64_t samples) {
  const uint64_t idleBegin = leds_ > 0 ? lastEnd_ : pulseRise;
  const uint64_t begin = count_ > 0 ? pulses_[0].rise : idleBegin;
  if (count_ > 0) emitBits(kNotKnown, samples);
  out_.emit((std::min)(begin, samples - 1), samples, ws2812::kRowErrors, ws2812::kClassCut, 0);
  forget();
}

uint64_t Ws2812Frame::oldestOpen(uint64_t otherwise) const {
  if (count_ > 0) return pulses_[0].rise;
  return leds_ > 0 ? (std::min)(lastEnd_, otherwise) : otherwise;
}

void Ws2812Frame::forget() {
  count_ = 0;
  leds_ = 0;
  lastEnd_ = 0;
  slow_ = false;
}

}
