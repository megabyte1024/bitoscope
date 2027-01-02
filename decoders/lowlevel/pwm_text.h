/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>

namespace bitoscope::decoders_lowlevel::pwm {

struct Periods {
  uint64_t count = 0;
  uint64_t high = 0;
  uint64_t total = 0;
};

std::string timeText(uint64_t samples, uint64_t count, uint64_t rateMilliHz);
std::string dutyText(const Periods& periods);
std::string signalText(const Periods& periods, uint64_t rateMilliHz);

}
