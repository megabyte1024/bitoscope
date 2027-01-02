/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace bitoscope::decoders_lowlevel {

struct ClockedLevels {
  uint64_t at = 0;
  uint32_t levels = 0;
};

class FrameSearch {
 public:
  FrameSearch(uint32_t dataLines, uint32_t itmSource) : dataLines_(dataLines), itmSource_(itmSource) {}

  bool add(const ClockedLevels& edge);

  struct Found {
    std::vector<ClockedLevels> edgesFromFrameStart;
    uint32_t source = 0;
  };
  std::optional<Found> search();

  void frameSeemedFound();
  void forgetEdges() { edges_.clear(); }
  void frameProvenGood();

 private:
  void searchLater(bool framesWereJudged);

  static constexpr size_t kFirstWindowBits = 12'288;
  static constexpr size_t kLargestWindowBits = 8 * kFirstWindowBits;
  static constexpr uint32_t kFailuresBeforeSkip = 8;
  static constexpr uint64_t kLongestSkipBits = 64 * kLargestWindowBits;

  uint32_t dataLines_;
  uint32_t itmSource_;
  std::vector<ClockedLevels> edges_;
  size_t windowBits_ = kFirstWindowBits;
  uint32_t failures_ = 0;
  uint64_t bitsToSkip_ = 0;
  uint64_t skipAfterFailure_ = 0;
};

}
