/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "flexray_frame.h"

namespace bitoscope::decoders_lowlevel {

struct FlexrayTiming {
  FlexrayTiming(uint64_t sampleRateMilliHz, uint64_t bitRate);
  uint64_t lateSamples() const;

  FlexrayBitClock clock{};
  uint64_t idle = 0;
  uint64_t longestLow = 0;
  uint64_t longestElement = 0;
  uint64_t wakeLeastBits = 0;
  uint64_t wakeMostBits = 0;
  uint64_t wakeIdleBits = 0;
  uint64_t wakeWindowBits = 0;
};

class FlexrayLine {
 public:
  using Sink = std::function<void(const FlexrayLine&, const FlexrayReading&)>;

  FlexrayLine(const FlexrayTiming& timing, const FlexraySetup& setup, Sink sink)
      : timing_(timing), setup_(setup), sink_(std::move(sink)) {}

  void start(bool level);
  void edge(uint64_t at, bool level);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  struct LowPulse {
    uint64_t begin = 0;
    uint64_t end = 0;
    bool told = false;
  };

  void advance(uint64_t position);
  void close(uint64_t known, FlexrayClosed closed);
  void readElement(const FlexrayElement& element);
  void lowPulse(uint64_t begin, uint64_t end);
  void tellAlone(uint64_t begin, uint64_t end);
  void settleWakeup();
  void tell(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls);

  const FlexrayTiming timing_;
  const FlexraySetup setup_;
  const Sink sink_;

  bool level_ = false;
  std::optional<uint64_t> highSince_{};
  std::vector<uint64_t> edges_{};
  std::optional<LowPulse> wakeup_{};
};

}
