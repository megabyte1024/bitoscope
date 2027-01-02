/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

enum class TapState : uint8_t {
  testLogicReset,
  runTestIdle,
  selectDrScan,
  captureDr,
  shiftDr,
  exit1Dr,
  pauseDr,
  exit2Dr,
  updateDr,
  selectIrScan,
  captureIr,
  shiftIr,
  exit1Ir,
  pauseIr,
  exit2Ir,
  updateIr,
};

inline constexpr uint32_t kTapStates = 16;

std::string_view nameOf(TapState state);

class TapTracker {
 public:
  void clock(bool tms);
  void reset();
  void narrow(std::span<const TapState> states);
  std::optional<TapState> state() const;

 private:
  uint32_t possible_ = (uint32_t{1} << kTapStates) - 1;
};

}
