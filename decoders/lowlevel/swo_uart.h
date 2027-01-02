/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "swo_line.h"

namespace bitoscope::decoders_lowlevel {

class SwoUart final : public SwoReader {
 public:
  SwoUart(SwoSink& sink, uint32_t framingErrorClass) : sink_(sink), held_(sink), errorClass_(framingErrorClass) {}
  SwoUart(const SwoUart&) = delete;
  SwoUart& operator=(const SwoUart&) = delete;

  void setBitTime(uint64_t samplesTimes65536);
  void start(bool level) override;
  void edge(uint64_t at, bool level) override;
  void advance(uint64_t position) override;
  void finish(uint64_t samples) override;
  uint64_t oldestOpen() const override;
  uint64_t restingUntil(uint64_t position) const override;

 private:
  static constexpr uint32_t kBitsOfFrame = 10;

  enum class State : uint8_t { waitsForHigh, idle, frame };

  uint64_t pointOf(uint32_t bit) const;
  void sample();

  SwoSink& sink_;
  HeldItem held_;
  uint32_t errorClass_;
  uint64_t bit_ = 0;
  State state_ = State::waitsForHigh;
  bool level_ = false;
  uint64_t begin_ = 0;
  uint32_t next_ = 0;
  uint8_t value_ = 0;
};

}
