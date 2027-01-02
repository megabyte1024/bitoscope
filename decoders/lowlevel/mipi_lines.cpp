/*
 * SPDX-License-Identifier: MIT
 */

#include "mipi_lines.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

void MipiLines::change(uint64_t at, bool sclkWas, bool sdataWas, bool sclkNow, bool sdataNow) {
  advance(at);
  lastChange_ = at;
  rested_ = false;
  if (!sclkWas && sclkNow) clockRose(at, sdataWas);
  if (sclkWas && !sclkNow) clockFell(at, sdataWas);
  if (!sclkNow && sdataWas != sdataNow) dataChangedWhileClockLow(at, sdataNow);
}

void MipiLines::clockRose(uint64_t at, bool sdataBefore) {
  // WHY: Target may put its bit out after falling edge (synchronous read), so it is read before next rise.
  if (waitsForNextRise_) listener_.bit({*clockRise_, at, sdataBefore});
  waitsForNextRise_ = false;
  clockRise_ = at;
  pulse_.reset();
}

void MipiLines::clockFell(uint64_t at, bool sdataBefore) {
  if (!clockRise_) return;
  if (listener_.targetDrivesNext()) {
    waitsForNextRise_ = true;
    return;
  }
  listener_.bit({*clockRise_, at, sdataBefore});
  clockRise_.reset();
}

void MipiLines::dataChangedWhileClockLow(uint64_t at, bool level) {
  if (level) {
    pulse_ = at;
    return;
  }
  if (!pulse_) return;
  clockRise_.reset();
  waitsForNextRise_ = false;
  listener_.sequenceStart(*pulse_, at);
  pulse_.reset();
}

void MipiLines::advance(uint64_t position) {
  if (rested_ || position < lastChange_ || position - lastChange_ < restSamples_) return;
  rested_ = true;
  pulse_.reset();
  clockRise_.reset();
  waitsForNextRise_ = false;
  listener_.rest(lastChange_ + restSamples_);
}

uint64_t MipiLines::oldestOpen() const {
  return (std::min)(pulse_.value_or(UINT64_MAX), clockRise_.value_or(UINT64_MAX));
}

}
