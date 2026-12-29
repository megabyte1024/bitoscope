/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <string>

namespace bitoscope::capture {

inline constexpr uint32_t kTriggeredWindowMinSamples = 8192;
inline constexpr uint32_t kTriggeredWindowMaxSamples = 1'048'576;

uint32_t triggeredWindowSamples(uint64_t rate_milli_hz);

std::expected<void, std::string> checkTriggeredWindow(uint32_t samples_per_window);

inline constexpr uint32_t kLargestWindowToJoin = 32'768;

uint32_t samplesPackedTogether(uint32_t samples_per_window);

inline constexpr uint64_t kTriggerLagMs = 500;
inline constexpr uint64_t kTriggerLagWindows = 4;

uint64_t triggerLagSamples(uint64_t rate_milli_hz, uint32_t samples_per_window);

uint64_t oldestHitSamples(uint64_t lag_samples, uint32_t samples_per_window);

}
