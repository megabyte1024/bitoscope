/*
 * SPDX-License-Identifier: MIT
 */

#include "jtag_tap.h"

#include <array>
#include <bit>
#include <cstddef>

namespace bitoscope::decoders_lowlevel {

namespace {

struct TapStep {
  std::string_view name;
  TapState whenLow;
  TapState whenHigh;
};

using enum TapState;

constexpr std::array<TapStep, kTapStates> kSteps{{
    {"Test-Logic-Reset", runTestIdle, testLogicReset},
    {"Run-Test/Idle", runTestIdle, selectDrScan},
    {"Select-DR-Scan", captureDr, selectIrScan},
    {"Capture-DR", shiftDr, exit1Dr},
    {"Shift-DR", shiftDr, exit1Dr},
    {"Exit1-DR", pauseDr, updateDr},
    {"Pause-DR", pauseDr, exit2Dr},
    {"Exit2-DR", shiftDr, updateDr},
    {"Update-DR", runTestIdle, selectDrScan},
    {"Select-IR-Scan", captureIr, testLogicReset},
    {"Capture-IR", shiftIr, exit1Ir},
    {"Shift-IR", shiftIr, exit1Ir},
    {"Exit1-IR", pauseIr, updateIr},
    {"Pause-IR", pauseIr, exit2Ir},
    {"Exit2-IR", shiftIr, updateIr},
    {"Update-IR", runTestIdle, selectDrScan},
}};

constexpr uint32_t only(TapState state) { return uint32_t{1} << static_cast<uint32_t>(state); }

}

std::string_view nameOf(TapState state) { return kSteps[static_cast<size_t>(state)].name; }

void TapTracker::clock(bool tms) {
  uint32_t next = 0;
  for (uint32_t left = possible_; left != 0; left &= left - 1) {
    const TapStep& step = kSteps[static_cast<size_t>(std::countr_zero(left))];
    next |= only(tms ? step.whenHigh : step.whenLow);
  }
  possible_ = next;
}

void TapTracker::reset() { possible_ = only(testLogicReset); }

void TapTracker::narrow(std::span<const TapState> states) {
  uint32_t allowed = 0;
  for (const TapState state : states) allowed |= only(state);
  possible_ = (possible_ & allowed) != 0 ? possible_ & allowed : allowed;
}

std::optional<TapState> TapTracker::state() const {
  if (!std::has_single_bit(possible_)) return std::nullopt;
  return static_cast<TapState>(std::countr_zero(possible_));
}

}
