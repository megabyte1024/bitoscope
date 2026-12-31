/*
 * SPDX-License-Identifier: MIT
 */

#include "attempt_error.h"

#include <format>

namespace bitoscope::acquisition {

using capture::FailureKind;

bool AttemptError::isRetryable() const {
  return !device_lost && (kind == FailureKind::StartUpLoss || no_data || source_before_first_chunk);
}

std::string describeLostStart(const AttemptError& error, uint64_t inactivity_timeout_ms) {
  if (error.source_before_first_chunk) {
    const bool ended = error.kind == FailureKind::EndedEarly;
    return std::format(
        "{}{}",
        ended ? "driver ended stream before its first chunk - " : "driver failed capture before its first chunk - ",
        error.source_message);
  }
  if (error.no_data) return std::format("no data arrived within {} ms of start", inactivity_timeout_ms);
  return std::format("{} samples missing at start", error.lost_samples);
}

}
