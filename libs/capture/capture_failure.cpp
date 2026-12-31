/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_failure.h"

#include <format>

namespace bitoscope::capture {

void nameFailure(CaptureFailure& failure) noexcept {
  if (!failure.message.empty()) return;
  explain(failure, [&failure] {
    const uint64_t at = failure.sample_index;
    const uint64_t samples = failure.lost_samples;
    switch (failure.kind) {
      case FailureKind::TriggerShortfall:
        return std::format("memory for capture cannot hold pre-trigger history: window at sample {} ({} samples) "
                           "found no room in it", at, samples);
      case FailureKind::StoreError:
        if (samples == 0) return std::format("samples from sample {} on could not be taken", at);
        return std::format("window at sample {} ({} samples) could not be stored, so nothing from it on is", at, samples);
      case FailureKind::StartUpLoss:
      case FailureKind::Gap:
      case FailureKind::Dropped:
      case FailureKind::EndedEarly:
        if (samples == 0) return std::format("nothing arrived from sample {} on", at);
        return std::format("samples {} to {} ({} samples) never arrived", at, at + samples - 1, samples);
      case FailureKind::Rejected:
        return std::format("chunk at sample {} was refused", at);
      case FailureKind::DriverIgnoresId:
      case FailureKind::Trigger:
      case FailureKind::Stalled:
        break;
    }
    return std::format("capture could not go on at sample {}", at);
  });
}

std::string windowNotStoredText(uint64_t sample, uint64_t samples, std::string_view why) {
  return std::format("window at sample {} ({} samples) could not be stored, so nothing from it on is: {}", sample, samples,
                     why.empty() ? std::string_view("no memory was left to say why") : why);
}

}
