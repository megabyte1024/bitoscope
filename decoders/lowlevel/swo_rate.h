/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "swo_line.h"
#include "swo_uart.h"

namespace bitoscope::decoders_lowlevel {

std::optional<uint64_t> swoBitTimeOf(std::span<const uint64_t> edges);

class SwoRateFinder final : public SwoReader {
 public:
  SwoRateFinder(SwoSink& sink, SwoUart& uart, uint64_t sampleRateMilliHz, uint32_t noRateClass)
      : sink_(sink), uart_(uart), silence_(sampleRateMilliHz / 1000 * 20 / kSwoSlowestBitRate + 1),
        patience_(sampleRateMilliHz / 1000 + 1), noRateClass_(noRateClass) {}
  SwoRateFinder(const SwoRateFinder&) = delete;
  SwoRateFinder& operator=(const SwoRateFinder&) = delete;

  void start(bool level) override;
  void edge(uint64_t at, bool level) override;
  void advance(uint64_t position) override;
  void finish(uint64_t samples) override;
  uint64_t oldestOpen() const override;
  uint64_t restingUntil(uint64_t position) const override;

 private:
  static constexpr size_t kIntervalsToDecide = 64;

  void decide();
  void giveUp();

  SwoSink& sink_;
  SwoUart& uart_;
  uint64_t silence_;
  uint64_t patience_;
  uint32_t noRateClass_;
  bool found_ = false;
  bool level_ = false;
  bool levelBefore_ = false;
  std::vector<uint64_t> edges_{};
};

}
