/*
 * SPDX-License-Identifier: MIT
 */

#include "pwm_line.h"

#include <algorithm>
#include <string>

#include "pwm_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kLongestPeriodSeconds = 10;
constexpr uint64_t kFewestSamplesInPeriod = 20;

}

PwmLine::PwmLine(uint64_t rateMilliHz, bool isActiveLow, const PwmLimits& limits, plugin::Annotations& out)
    : rate_(rateMilliHz), isActiveLow_(isActiveLow), limits_(limits), out_(out), run_(rateMilliHz, out) {}

uint64_t PwmLine::restLimit() const {
  const uint64_t longest = rate_ * kLongestPeriodSeconds / 1'000;
  const uint64_t recent = (std::max)(period_, previousPeriod_);
  return recent == 0 ? longest : (std::min)(2 * recent, longest);
}

void PwmLine::edge(uint64_t at, bool isHigh) {
  advance(at);
  if (isStill_) {
    out_.emit(at, at + 1, pwm::kRowEvents, pwm::kClassStartsAgain, 0);
    isStill_ = false;
  }
  isHigh_ = isHigh;
  lastEdge_ = at;
  if (isHigh != isActiveLow_) {
    if (rise_) endPeriod(at);
    rise_ = at;
  } else if (rise_) {
    fall_ = at;
    checkPulse(*rise_, at);
  }
}

void PwmLine::advance(uint64_t last) {
  if (isStill_ || last <= lastEdge_ + restLimit()) return;
  run_.close();
  out_.emit(lastEdge_, lastEdge_ + restLimit() + 1, pwm::kRowEvents,
            isHigh_ ? pwm::kClassStaysHigh : pwm::kClassStaysLow, 0);
  isStill_ = true;
  rise_.reset();
  period_ = 0;
  previousPeriod_ = 0;
}

void PwmLine::checkPulse(uint64_t rise, uint64_t fall) {
  const uint64_t pulse = fall - rise;
  if (pulse < limits_.shortestPulse) error(rise, fall, pwm::kClassPulseShort, pwm::timeText(pulse, 1, rate_));
  if (pulse > limits_.longestPulse) error(rise, fall, pwm::kClassPulseLong, pwm::timeText(pulse, 1, rate_));
}

void PwmLine::endPeriod(uint64_t next) {
  const uint64_t pulse = fall_ - *rise_;
  previousPeriod_ = period_;
  period_ = next - *rise_;
  const bool isShortOfSamples = period_ < kFewestSamplesInPeriod;
  if (isShortOfSamples && !wasShortOfSamples_) {
    error(fall_, next, pwm::kClassFewSamples, std::to_string(period_));
  }
  wasShortOfSamples_ = isShortOfSamples;
  const pwm::Periods one{.count = 1, .high = pulse, .total = period_};
  if (pulse * 100 < limits_.lowestDuty * period_) error(fall_, next, pwm::kClassDutyLow, pwm::dutyText(one));
  if (pulse * 100 > limits_.highestDuty * period_) error(fall_, next, pwm::kClassDutyHigh, pwm::dutyText(one));
  run_.add(*rise_, fall_, next);
}

void PwmLine::error(uint64_t begin, uint64_t end, uint32_t cls, std::string_view text) {
  out_.emitBytes(begin, end, pwm::kRowErrors, cls, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

uint64_t PwmLine::oldestOpenAt(uint64_t position) {
  if (position > 0) advance(position - 1);
  if (run_.isOpen()) return run_.begin();
  if (rise_) return *rise_;
  return isStill_ ? position : lastEdge_;
}

void PwmLine::finish(uint64_t samples) {
  if (samples > 0) advance(samples - 1);
  run_.close();
}

}
