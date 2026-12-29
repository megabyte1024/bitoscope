/*
 * SPDX-License-Identifier: MIT
 */

#include "stream_lag.h"

#include "mul_div.h"

namespace bitoscope::capture {

uint64_t StreamLag::behindMs(uint64_t now_ms, uint64_t arrived_samples) {
  constexpr uint64_t kMilliHzMsPerSample = 1'000'000;
  constexpr uint64_t kStreamMsPerMsOfClockDrift = 1'000;
  const uint64_t stream_ms = fixed_math::mulDivFloor(arrived_samples, kMilliHzMsPerSample, sample_rate_milli_hz_);
  const int64_t delay_ms = static_cast<int64_t>(now_ms - stream_ms);
  if (promptest_) {
    const uint64_t drift_ms = (stream_ms - promptest_->stream_ms) / kStreamMsPerMsOfClockDrift;
    const int64_t prompt_ms = promptest_->delay_ms + static_cast<int64_t>(drift_ms);
    if (delay_ms > prompt_ms) return static_cast<uint64_t>(delay_ms - prompt_ms);
  }
  promptest_ = Promptest{delay_ms, stream_ms};
  return 0;
}

}
