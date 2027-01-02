/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "wiegand_formats.h"

namespace bitoscope::decoders_lowlevel {

struct WiegandTimes {
  explicit WiegandTimes(uint64_t rateMilliHz);

  uint64_t shortestPulse = 0;
  uint64_t longestPulse = 0;
  uint64_t shortestDistance = 0;
  uint64_t pause = 0;
  uint64_t lateness = 0;
};

class WiegandLines {
 public:
  static constexpr size_t kMostBits = 255;

  WiegandLines(const WiegandTimes& times, WiegandMessages& messages, plugin::Annotations& out)
      : times_(times), messages_(messages), out_(out) {}
  WiegandLines(const WiegandLines&) = delete;
  WiegandLines& operator=(const WiegandLines&) = delete;

  void start(bool isLow0, bool isLow1) { isLow_ = {isLow0, isLow1}; }
  void change(uint64_t at, bool isLow0, bool isLow1);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples) { advance(samples); }

 private:
  enum class State : uint8_t { beforeFirstPause, reading, broken };

  void advance(uint64_t position);
  void fall(uint64_t at, uint32_t line);
  void rise(uint64_t at, uint32_t line);
  void bit(uint64_t begin, uint64_t end, bool value);
  void error(uint64_t begin, uint64_t end, WiegandClass cls);

  const WiegandTimes times_;
  WiegandMessages& messages_;
  plugin::Annotations& out_;
  State state_ = State::beforeFirstPause;
  std::array<bool, 2> isLow_{};
  std::array<uint64_t, 2> fall_{};
  uint64_t lastEdge_ = 0;
  uint64_t lastFall_ = 0;
  std::optional<uint64_t> bothSince_{};
  std::vector<WiegandBit> message_{};
};

}
