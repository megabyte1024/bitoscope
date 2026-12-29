/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "viewport.h"

namespace bitoscope::waveform_view {

uint64_t liveViewTotal(uint64_t arrivedSamples, uint64_t requestedSamples);

struct CarriedView {
  double samplesPerPixel = 1.0;
  double timeZeroPixel = 0.0;
  uint64_t requestedSamples = 0;
  uint64_t sampleRateMilliHz = 0;
  uint32_t widthPixels = 0;
};

CarriedView carriedViewOf(const Viewport& viewport, uint64_t requestedSamples);

bool viewForCapture(Viewport& viewport, const std::optional<CarriedView>& carried, uint64_t requestedSamples,
                    uint64_t totalSamples);

class LiveEdge {
 public:
  void placed(const Viewport& viewport, bool carried, uint64_t arrived);
  bool follow(Viewport& viewport, uint64_t arrived);

 private:
  void leftBehind(const Viewport& viewport, uint64_t arrived);

  bool follows_ = false;
  bool newestAtEdge_ = false;
  uint64_t arrived_ = 0;
  uint32_t widthPixels_ = 0;
  double samplesPerPixel_ = 0.0;
  double firstVisibleSample_ = 0.0;
};

inline constexpr uint64_t kIdleViewSamples = 1000;
uint64_t idleViewTotal(uint64_t requestedSamples);

void fitIdleView(Viewport& viewport, uint64_t requestedSamples);

}
