/*
 * SPDX-License-Identifier: MIT
 */

#include "wayland_output.h"

#include <cmath>

namespace bitoscope::gui_linux {

std::optional<LogicalSize> waylandLogicalOutputSize(int32_t modeWidth, int32_t modeHeight,
                                                    float outputScale,
                                                    std::optional<float> windowScale) {
  if (modeWidth <= 0 || modeHeight <= 0) {
    return std::nullopt;
  }
  const auto toNumerator = [](float scale) { return std::lround(static_cast<double>(scale) * 120.0); };
  int64_t numerator = toNumerator(outputScale);
  if (windowScale.has_value()) {
    const int64_t windowNumerator = toNumerator(*windowScale);
    const bool windowIsOnThisOutput = windowNumerator > 0 && (windowNumerator + 119) / 120 * 120 == numerator;
    if (windowIsOnThisOutput) {
      numerator = windowNumerator;
    }
  }
  if (numerator <= 0) {
    return std::nullopt;
  }
  return LogicalSize{static_cast<int32_t>(int64_t{modeWidth} * 120 / numerator),
                     static_cast<int32_t>(int64_t{modeHeight} * 120 / numerator)};
}

}
