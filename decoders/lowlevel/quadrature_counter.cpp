/*
 * SPDX-License-Identifier: MIT
 */

#include "quadrature_counter.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>

#include "numbers_as_text.h"
#include "quadrature_classes.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kStillMilliseconds = 500;
constexpr int64_t kIndexPlayInSteps = 2;

int phaseOf(bool isA, bool isB) {
  constexpr std::array<int, 4> kPhases{0, 1, 3, 2};
  return kPhases[(isA ? 1u : 0u) | (isB ? 2u : 0u)];
}

std::string signedText(int64_t value) {
  const auto magnitude = static_cast<uint64_t>(std::llabs(value));
  return std::format("{}{}", value < 0 ? "-" : "", display_text::withThousands(magnitude));
}

}

QuadratureCounter::QuadratureCounter(uint64_t rateMilliHz, uint64_t stepsPerTurn, plugin::Annotations& out)
    : stillAfter_((std::max)(rateMilliHz * kStillMilliseconds / 1'000'000, uint64_t{1})),
      stepsPerTurn_(static_cast<int64_t>(stepsPerTurn)),
      out_(out),
      run_(rateMilliHz, stepsPerTurn, out) {}

void QuadratureCounter::start(bool isA, bool isB, bool isIndex) {
  phase_ = phaseOf(isA, isB);
  isIndex_ = isIndex;
}

void QuadratureCounter::change(uint64_t at, bool isA, bool isB, bool isIndex) {
  restUntil(at);
  lastChange_ = at;
  const int phase = phaseOf(isA, isB);
  const int moved = (phase - phase_ + 4) % 4;
  phase_ = phase;
  if (moved == 1) step(at, 1);
  if (moved == 3) step(at, -1);
  if (moved == 2) skip(at);
  if (isIndex && !isIndex_) indexPulse(at);
  isIndex_ = isIndex;
}

void QuadratureCounter::restUntil(uint64_t position) {
  if (run_.isOpen() && position > run_.last() + stillAfter_) run_.close();
  if (!isMoving_ || position <= lastChange_ + stillAfter_) return;
  run_.close();
  tell(lastChange_, lastChange_ + stillAfter_ + 1, quadrature::kRowEvents, quadrature::kClassStandsStill, place());
  isMoving_ = false;
}

void QuadratureCounter::step(uint64_t at, int way) {
  position_ += way;
  isMoving_ = true;
  if (way_ != 0 && way_ != way) {
    tell(at, at + 1, quadrature::kRowEvents, quadrature::kClassDirectionChange,
         std::format("to {}, {}", way > 0 ? "forward" : "backward", place()));
  }
  way_ = way;
  run_.add(at, way, place());
}

void QuadratureCounter::skip(uint64_t at) {
  run_.close();
  out_.emit(at, at + 1, quadrature::kRowErrors, quadrature::kClassSkippedState, 0);
  way_ = 0;
  isUncertain_ = true;
  isIntervalBroken_ = true;
  isMoving_ = true;
}

void QuadratureCounter::indexPulse(uint64_t at) {
  std::string text = place();
  if (indexPosition_ && !isIntervalBroken_) {
    const int64_t since = position_ - *indexPosition_;
    text += std::format(", {} {} since last one", signedText(since), std::llabs(since) == 1 ? "step" : "steps");
    compareWithTurn(at, since);
  }
  tell(at, at + 1, quadrature::kRowEvents, quadrature::kClassIndex, text);
  indexPosition_ = position_;
  isIntervalBroken_ = false;
}

void QuadratureCounter::compareWithTurn(uint64_t at, int64_t since) {
  if (stepsPerTurn_ == 0) return;
  int64_t expected = 0;
  if (std::llabs(since - stepsPerTurn_) < std::llabs(since)) expected = stepsPerTurn_;
  if (std::llabs(since + stepsPerTurn_) < std::llabs(since - expected)) expected = -stepsPerTurn_;
  // WHY: Edges of index pulse lie anywhere beside those of A and B, and other side of pulse is met on way back.
  if (std::llabs(since - expected) <= kIndexPlayInSteps) return;
  tell(at, at + 1, quadrature::kRowErrors, quadrature::kClassWrongCount,
       std::format("{} steps, expected {}", signedText(since), signedText(expected)));
}

std::string QuadratureCounter::place() const {
  return std::format("position {}{}", isUncertain_ ? "about " : "", signedText(position_));
}

void QuadratureCounter::tell(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text) {
  out_.emitBytes(begin, end, row, cls, {reinterpret_cast<const uint8_t*>(text.data()), text.size()});
}

uint64_t QuadratureCounter::oldestOpenAt(uint64_t position) {
  restUntil(position);
  if (run_.isOpen()) return run_.begin();
  return isMoving_ ? lastChange_ : position;
}

void QuadratureCounter::finish(uint64_t samples) {
  restUntil(samples);
  run_.close();
}

}
