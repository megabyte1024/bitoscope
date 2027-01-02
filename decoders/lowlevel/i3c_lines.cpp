/*
 * SPDX-License-Identifier: MIT
 */

#include "i3c_lines.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kTargetResetTransitions = 14;
constexpr uint32_t kHdrExitFalls = 4;
constexpr uint32_t kHdrRestartFalls = 2;

}

void I3cLines::noteSda(uint64_t at, bool level) {
  if (falls_ == 0) {
    if (level) return;
    patternBegin_ = at;
  }
  ++transitions_;
  if (!level) ++falls_;
}

std::optional<I3cPattern> I3cLines::patternAtRise(bool sda) const {
  if (transitions_ >= kTargetResetTransitions) return I3cPattern::targetReset;
  if (falls_ >= kHdrExitFalls) return I3cPattern::hdrExit;
  if (bus_.inHdr() && falls_ == kHdrRestartFalls && sda) return I3cPattern::hdrRestart;
  return std::nullopt;
}

void I3cLines::change(uint64_t at, bool sclWas, bool sdaWas, bool sclNow, bool sdaNow) {
  advance(at);
  lastChange_ = at;
  rested_ = false;
  const bool rising = !sclWas && sclNow;
  if (!sclWas && sdaWas != sdaNow) noteSda(at, sdaNow);
  if (rising) {
    const std::optional<I3cPattern> found = patternAtRise(sdaNow);
    const uint64_t begin = patternBegin_;
    forgetPattern();
    if (found) {
      clocked_ = false;
      bus_.pattern(*found, begin, at);
      if (*found == I3cPattern::hdrExit && sdaNow) {
        bus_.condition(at, false, std::nullopt);
        idleSinceStop_ = true;
      }
      return;
    }
  }
  if (sclWas && !sclNow) {
    if (clocked_) bus_.bit(clock_.rise, at, clock_.level);
    clocked_ = false;
  }
  const bool bothFell = sclWas && sdaWas && !sclNow && !sdaNow;
  if (!bus_.inHdr() && ((sclWas && sclNow) || (bothFell && idleSinceStop_))) {
    const bool start = sdaWas;
    bus_.condition(at, start, clocked_ ? std::optional(clock_) : std::nullopt);
    clocked_ = false;
    idleSinceStop_ = !start;
  } else if (rising) {
    clocked_ = true;
    clock_ = {at, sdaNow};
    bus_.rise(at);
  }
  if (!sclNow || !sdaNow) idleSinceStop_ = false;
}

void I3cLines::advance(uint64_t position) {
  if (rested_ || position - lastChange_ < rest_) return;
  rested_ = true;
  forgetPattern();
  bus_.rest(lastChange_ + rest_);
}

void I3cLines::finish(uint64_t end) {
  advance(end);
  if (clocked_ && bus_.insideWord()) bus_.bit(clock_.rise, end, clock_.level);
  bus_.finish(end);
}

uint64_t I3cLines::oldestOpen() const {
  uint64_t oldest = bus_.oldestOpen();
  if (clocked_ && bus_.takesBits()) oldest = (std::min)(oldest, clock_.rise);
  if (falls_ > 0) oldest = (std::min)(oldest, patternBegin_);
  return oldest;
}

}
