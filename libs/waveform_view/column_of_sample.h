/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

namespace bitoscope::waveform_view {

constexpr double columnOfSample(uint64_t sample, double firstVisibleSample, double samplesPerPixel) {
  return (static_cast<double>(sample) - firstVisibleSample) / samplesPerPixel;
}

}
