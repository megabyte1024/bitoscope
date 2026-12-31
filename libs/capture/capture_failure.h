/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace bitoscope::capture {

enum class FailureKind {
  StartUpLoss,
  Gap,
  Dropped,
  Rejected,
  DriverIgnoresId,
  Trigger,
  TriggerShortfall,
  Stalled,
  EndedEarly,
  StoreError
};

struct CaptureFailure {
  FailureKind kind = FailureKind::Rejected;
  uint64_t sample_index = 0;
  uint64_t lost_samples = 0;
  std::string message;
};

template <typename Text>
void explain(CaptureFailure& failure, const Text& text) noexcept {
  try {
    failure.message = text();
  } catch (...) {
  }
}

void nameFailure(CaptureFailure& failure) noexcept;

std::string windowNotStoredText(uint64_t sample, uint64_t samples, std::string_view why);

}
