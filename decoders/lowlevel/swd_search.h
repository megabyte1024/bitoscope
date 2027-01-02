/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace bitoscope::decoders_lowlevel {

class SwdSearch {
 public:
  void restart();
  void restartAfterRefusal(uint32_t turnaround);

  bool transferEndsHere(uint64_t last64Bits, uint32_t turnaround);

  std::optional<bool> overrunDetectionFound() const { return overrunDetectionFound_; }

 private:
  struct Chain {
    uint32_t transfers = 0;
    std::optional<bool> overrunDetection{};
  };

  static constexpr uint32_t kTransfersThatProve = 4;
  static constexpr size_t kRemembered = 64;

  const Chain& chainBefore(uint32_t clocks) const { return chains_[(clock_ - clocks) % kRemembered]; }
  bool onlyOneReading(uint32_t clocksOfTransfer) const;

  std::array<Chain, kRemembered> chains_{};
  uint64_t clock_ = kRemembered;
  std::optional<bool> overrunDetectionFound_{};
};

}
