/*
 * SPDX-License-Identifier: MIT
 */

#include "triggered_window.h"

#include <algorithm>
#include <format>
#include <limits>

#include "numbers_as_text.h"
#include "row_engine.h"

namespace bitoscope::capture {

namespace {

constexpr uint64_t kUnit = trigger_row::RowEngine::kWindowUnitSamples;

static_assert(kTriggeredWindowMinSamples % kUnit == 0 && kTriggeredWindowMaxSamples % kUnit == 0);

}

uint32_t triggeredWindowSamples(uint64_t rate_milli_hz) {
  uint64_t window = kTriggeredWindowMinSamples;
  while (window < kTriggeredWindowMaxSamples && rate_milli_hz >= 750'000 * window) {
    window *= 2;
  }
  return static_cast<uint32_t>(window);
}

std::expected<void, std::string> checkTriggeredWindow(uint32_t samples_per_window) {
  if (samples_per_window % kUnit == 0) return {};
  return std::unexpected(std::format("trigger needs window length that is multiple of {} samples, got {}", kUnit,
                                     display_text::withThousands(samples_per_window)));
}

uint32_t samplesPackedTogether(uint32_t samples_per_window) {
  const bool short_window = samples_per_window >= kTriggeredWindowMinSamples && samples_per_window <= kLargestWindowToJoin;
  return short_window && kTriggeredWindowMaxSamples % samples_per_window == 0 ? kTriggeredWindowMaxSamples
                                                                              : samples_per_window;
}

uint64_t triggerLagSamples(uint64_t rate_milli_hz, uint32_t samples_per_window) {
  constexpr uint64_t kMilliHzMsPerSample = 1'000'000 / kTriggerLagMs;
  const uint64_t in_time = rate_milli_hz / kMilliHzMsPerSample + (rate_milli_hz % kMilliHzMsPerSample != 0 ? 1 : 0);
  return (std::max)(in_time, kTriggerLagWindows * samples_per_window);
}

uint64_t oldestHitSamples(uint64_t lag_samples, uint32_t samples_per_window) {
  constexpr uint64_t kMostLeftOfWord = 63;
  if (lag_samples == 0) return 0;
  const uint64_t further = samples_per_window + kMostLeftOfWord;
  constexpr uint64_t kMost = std::numeric_limits<uint64_t>::max();
  return lag_samples > kMost - further ? kMost : lag_samples + further;
}

}
