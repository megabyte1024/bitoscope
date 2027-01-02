/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <limits>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "pwm_run.h"

namespace bitoscope::decoders_lowlevel {

struct PwmLimits {
  uint64_t shortestPulse = 0;
  uint64_t longestPulse = std::numeric_limits<uint64_t>::max();
  uint64_t lowestDuty = 0;
  uint64_t highestDuty = 100;
};

class PwmLine {
 public:
  PwmLine(uint64_t rateMilliHz, bool isActiveLow, const PwmLimits& limits, plugin::Annotations& out);
  PwmLine(const PwmLine&) = delete;
  PwmLine& operator=(const PwmLine&) = delete;

  void start(bool isHigh) { isHigh_ = isHigh; }
  void edge(uint64_t at, bool isHigh);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  uint64_t restLimit() const;
  void advance(uint64_t last);
  void checkPulse(uint64_t rise, uint64_t fall);
  void endPeriod(uint64_t next);
  void error(uint64_t begin, uint64_t end, uint32_t cls, std::string_view text);

  const uint64_t rate_;
  const bool isActiveLow_;
  const PwmLimits limits_;
  plugin::Annotations& out_;
  PwmRun run_;
  std::optional<uint64_t> rise_{};
  uint64_t fall_ = 0;
  uint64_t period_ = 0;
  uint64_t previousPeriod_ = 0;
  uint64_t lastEdge_ = 0;
  bool isHigh_ = false;
  bool isStill_ = false;
  bool wasShortOfSamples_ = false;
};

}
