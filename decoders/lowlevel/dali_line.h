/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "dali_frames.h"

namespace bitoscope::decoders_lowlevel {

class DaliLine {
 public:
  DaliLine(const DaliTimes& times, DaliFrames& frames) : times_(times), frames_(frames) {}
  DaliLine(const DaliLine&) = delete;
  DaliLine& operator=(const DaliLine&) = delete;

  void start(bool isRest) { isRest_ = isRest; }
  void edge(uint64_t at, bool isRest);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  void advance(uint64_t position);
  void begin(uint64_t at);
  void read(uint64_t at, bool isRest);
  void middle(uint64_t at, bool value);
  void endLastBit(uint64_t limit);
  void endFrame();
  void breakOff(uint64_t limit);
  uint32_t halvesIn(uint64_t samples) const;

  const DaliTimes times_;
  DaliFrames& frames_;
  DaliFrame frame_{};
  uint64_t begin_ = 0;
  uint64_t last_ = 0;
  uint64_t middle_ = 0;
  std::optional<uint64_t> boundary_{};
  bool isRest_ = false;
  bool isReading_ = false;
  bool atBoundary_ = false;
  bool isDownTold_ = false;
};

}
