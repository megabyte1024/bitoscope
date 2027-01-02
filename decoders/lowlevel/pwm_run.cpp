/*
 * SPDX-License-Identifier: MIT
 */

#include "pwm_run.h"

#include <string>

#include "pwm_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMostPeriods = 1'000;

bool isAlike(uint64_t value, uint64_t first) {
  constexpr uint64_t kShareOfLength = 100;
  constexpr uint64_t kUncertainSamplesOfTwoLengths = 2;
  const uint64_t distance = value > first ? value - first : first - value;
  return distance <= kUncertainSamplesOfTwoLengths || distance * kShareOfLength <= first;
}

}

void PwmRun::add(uint64_t rise, uint64_t fall, uint64_t next) {
  const uint64_t high = fall - rise;
  const uint64_t period = next - rise;
  if (isOpen() && !(isAlike(high, firstHigh_) && isAlike(period, firstPeriod_))) close();
  if (!isOpen()) {
    begin_ = rise;
    firstHigh_ = high;
    firstPeriod_ = period;
  }
  ++periods_.count;
  periods_.high += high;
  periods_.total += period;
  end_ = next;
  const uint64_t oneSecond = rate_ / 1'000;
  if (periods_.count == kMostPeriods || end_ - begin_ >= oneSecond) close();
}

void PwmRun::close() {
  if (!isOpen()) return;
  const std::string text = pwm::signalText(periods_, rate_);
  out_.emitBytes(begin_, end_, pwm::kRowSignal, pwm::kClassSignal,
                 {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
  periods_ = {};
}

}
