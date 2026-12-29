/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

namespace bitoscope::capture {

class StreamLag {
 public:
  explicit StreamLag(uint64_t sample_rate_milli_hz) : sample_rate_milli_hz_(sample_rate_milli_hz) {}

  uint64_t behindMs(uint64_t now_ms, uint64_t arrived_samples);

 private:
  struct Promptest {
    int64_t delay_ms = 0;
    uint64_t stream_ms = 0;
  };

  uint64_t sample_rate_milli_hz_ = 0;
  std::optional<Promptest> promptest_;
};

}
