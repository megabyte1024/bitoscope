/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct Ws2812Pulse {
  uint64_t rise = 0;
  uint64_t fall = 0;
};

struct Ws2812Lengths {
  uint64_t oneFast = 0;
  uint64_t oneSlow = 0;
  uint64_t slowPeriod = 0;
  uint64_t bitFast = 0;
  uint64_t bitSlow = 0;
};

class Ws2812Frame {
 public:
  static constexpr size_t kMostBits = 32;
  static constexpr uint64_t kNotKnown = std::numeric_limits<uint64_t>::max();

  Ws2812Frame(const Ws2812Lengths& lengths, std::string_view order, plugin::Annotations& out)
      : lengths_(lengths), order_(order), out_(out) {}
  Ws2812Frame(const Ws2812Frame&) = delete;
  Ws2812Frame& operator=(const Ws2812Frame&) = delete;

  void add(const Ws2812Pulse& pulse) { pulses_[count_++] = pulse; }
  bool hasWholeLed() const { return count_ == bitsPerLed(); }
  uint64_t wholeLedEndsBy() const;
  void endLed(uint64_t nextRise, uint64_t samples);
  void discard(uint64_t samples);
  void latch(uint64_t fall, uint64_t reset);
  void cut(uint64_t pulseRise, uint64_t samples);

  bool isOpen() const { return count_ > 0 || leds_ > 0; }
  uint64_t oldestOpen(uint64_t otherwise) const;

 private:
  size_t bitsPerLed() const { return order_.size() * 8; }
  bool speedIsSlow();
  uint64_t bitLength() const { return slow_ ? lengths_.bitSlow : lengths_.bitFast; }
  uint64_t bitEnd(size_t i, uint64_t nextRise, uint64_t samples) const;
  uint64_t emitBits(uint64_t nextRise, uint64_t samples);
  void emitColor();
  void forget();

  const Ws2812Lengths lengths_;
  const std::string_view order_;
  plugin::Annotations& out_;
  std::array<Ws2812Pulse, kMostBits> pulses_{};
  size_t count_ = 0;
  uint64_t leds_ = 0;
  uint64_t lastEnd_ = 0;
  uint64_t word_ = 0;
  bool slow_ = false;
};

}
