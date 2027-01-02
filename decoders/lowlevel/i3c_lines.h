/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "i3c_bus.h"

namespace bitoscope::decoders_lowlevel {

class I3cLines {
 public:
  I3cLines(I3cBus& bus, uint64_t rest) : bus_(bus), rest_(rest) {}

  void change(uint64_t at, bool sclWas, bool sdaWas, bool sclNow, bool sdaNow);
  void advance(uint64_t position);
  void finish(uint64_t end);
  uint64_t oldestOpen() const;

 private:
  void noteSda(uint64_t at, bool level);
  std::optional<I3cPattern> patternAtRise(bool sda) const;
  void forgetPattern() { transitions_ = falls_ = 0; }

  I3cBus& bus_;
  uint64_t rest_;
  uint64_t lastChange_ = 0;
  bool rested_ = false;
  bool idleSinceStop_ = false;

  bool clocked_ = false;
  I3cClock clock_{};

  uint32_t transitions_ = 0;
  uint32_t falls_ = 0;
  uint64_t patternBegin_ = 0;
};

}
