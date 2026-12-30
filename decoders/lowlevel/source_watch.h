/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <bitset>
#include <cstdint>

#include "tpiu_frame.h"

namespace bitoscope::decoders_lowlevel {

class SourceWatch {
 public:
  void frameRead(const TpiuFrameValues& frame);
  void frameProvenInPlace();
  void restart() { *this = SourceWatch(); }

  bool tooManyNewSources() const { return tooMany_; }

 private:
  static constexpr uint32_t kFramesInWindow = 32;
  static constexpr size_t kWindowsCounted = 4;
  static constexpr size_t kMostNewSources = 3;

  void endWindow();

  std::bitset<128> known_;
  std::bitset<128> named_;
  uint32_t frames_ = 0;
  bool firstWindow_ = true;
  std::array<size_t, kWindowsCounted> newInWindow_{};
  size_t window_ = 0;
  bool tooMany_ = false;
};

}
