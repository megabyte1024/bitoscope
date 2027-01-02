/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class DshotFrame {
 public:
  static constexpr size_t kBits = 16;

  explicit DshotFrame(plugin::Annotations& out) : out_(out) {}
  DshotFrame(const DshotFrame&) = delete;
  DshotFrame& operator=(const DshotFrame&) = delete;

  void addPulse(uint64_t rise, uint64_t fall) { pulses_[count_++] = {rise, fall}; }
  void clear() { count_ = 0; }
  size_t bits() const { return count_; }
  uint64_t firstRise() const { return pulses_[0].rise; }
  uint64_t lastRise() const { return pulses_[count_ - 1].rise; }
  uint64_t firstPeriod() const { return pulses_[1].rise - pulses_[0].rise; }
  uint64_t span() const { return lastRise() - firstRise(); }
  uint64_t period() const { return (span() + (count_ - 1) / 2) / (count_ - 1); }
  uint64_t end() const { return lastRise() + period(); }

  bool hasOddPulse();
  void emitBits(uint64_t samples);
  void emitWhole(bool inverted, uint64_t samples);

 private:
  struct Pulse {
    uint64_t rise = 0;
    uint64_t fall = 0;
  };
  bool isOne(size_t i) const;
  uint64_t bitEnd(size_t i, uint64_t samples) const;

  std::array<Pulse, kBits> pulses_{};
  size_t count_ = 0;
  plugin::Annotations& out_;
};

}
