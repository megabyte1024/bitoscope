/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string_view>

#include "bitoscope_decoder_cpp.h"
#include "ws2812_frame.h"

namespace bitoscope::decoders_lowlevel {

struct Ws2812Times {
  explicit Ws2812Times(uint64_t rateMilliHz);

  Ws2812Lengths lengths{};
  uint64_t shortestPulse = 0;
  uint64_t longestHigh = 0;
  uint64_t reset = 0;
  uint64_t lateness = 0;
};

class Ws2812Line {
 public:
  Ws2812Line(const Ws2812Times& times, std::string_view order, plugin::Annotations& out)
      : times_(times), frame_(times.lengths, order, out), out_(out) {}
  Ws2812Line(const Ws2812Line&) = delete;
  Ws2812Line& operator=(const Ws2812Line&) = delete;

  void start(bool isHigh) { isHigh_ = isHigh; }
  void edge(uint64_t at, bool isHigh);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  void advance(uint64_t position);
  void rise(uint64_t at);
  void fall(uint64_t at);
  void wrongPulse(uint64_t begin, uint64_t end);

  const Ws2812Times times_;
  Ws2812Frame frame_;
  plugin::Annotations& out_;
  uint64_t rise_ = 0;
  uint64_t fall_ = 0;
  bool isHigh_ = false;
  bool isArmed_ = false;
};

}
