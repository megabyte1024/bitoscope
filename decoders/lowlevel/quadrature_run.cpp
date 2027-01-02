/*
 * SPDX-License-Identifier: MIT
 */

#include "quadrature_run.h"

#include <format>
#include <utility>

#include "mul_div.h"
#include "numbers_as_text.h"
#include "quadrature_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMostSteps = 1'000;

uint64_t threeDigits(uint64_t value) {
  uint64_t step = 1;
  while (value / step >= 1'000) step *= 10;
  return (value + step / 2) / step * step;
}

}

void QuadratureRun::add(uint64_t at, int way, std::string place) {
  if (isOpen() && way != way_) close();
  if (!isOpen()) begin_ = at;
  way_ = way;
  last_ = at;
  place_ = std::move(place);
  ++count_;
  const uint64_t oneSecond = rate_ / 1'000;
  if (count_ == kMostSteps || at - begin_ >= oneSecond) close();
}

std::string QuadratureRun::speedText() const {
  if (count_ < 2) return "";
  const uint64_t duration = last_ - begin_;
  const bool isInTurns = stepsPerTurn_ != 0;
  const uint64_t speed = threeDigits(
      isInTurns ? fixed_math::mulDivRound((count_ - 1) * 60, rate_, duration * 1'000 * stepsPerTurn_)
                : fixed_math::mulDivRound(count_ - 1, rate_, duration * 1'000));
  if (speed == 0) return "";
  return std::format(", {} {}", display_text::withThousands(speed), isInTurns ? "rpm" : "steps/s");
}

void QuadratureRun::close() {
  if (!isOpen()) return;
  const std::string text = std::format("{} {}, {}{}", display_text::withThousands(count_),
                                       count_ == 1 ? "step" : "steps", place_, speedText());
  out_.emitBytes(begin_, last_ + 1, quadrature::kRowSteps,
                 way_ > 0 ? quadrature::kClassForward : quadrature::kClassBackward,
                 {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
  count_ = 0;
}

}
