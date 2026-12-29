/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

namespace bitoscope::gui_devices {

inline constexpr int kDriverEndsInARow = 3;
inline constexpr std::uint64_t kDriverRunsWellAfterMs = 10'000;

class DriverEnds {
 public:
  void opened(std::uint64_t nowMs);
  bool endedAndMayStartAgain(std::uint64_t nowMs);
  void pauseOver() { heldOff_ = false; }

  bool heldOff() const { return heldOff_; }

 private:
  int endsInARow_ = 0;
  std::optional<std::uint64_t> openedAtMs_;
  bool heldOff_ = false;
};

}
