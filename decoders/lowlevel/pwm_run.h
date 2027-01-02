/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "bitoscope_decoder_cpp.h"
#include "pwm_text.h"

namespace bitoscope::decoders_lowlevel {

class PwmRun {
 public:
  PwmRun(uint64_t rateMilliHz, plugin::Annotations& out) : rate_(rateMilliHz), out_(out) {}
  PwmRun(const PwmRun&) = delete;
  PwmRun& operator=(const PwmRun&) = delete;

  void add(uint64_t rise, uint64_t fall, uint64_t next);
  void close();
  bool isOpen() const { return periods_.count > 0; }
  uint64_t begin() const { return begin_; }

 private:
  const uint64_t rate_;
  plugin::Annotations& out_;
  pwm::Periods periods_{};
  uint64_t firstHigh_ = 0;
  uint64_t firstPeriod_ = 0;
  uint64_t begin_ = 0;
  uint64_t end_ = 0;
};

}
