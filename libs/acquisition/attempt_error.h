/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "capture_failure.h"

namespace bitoscope::acquisition {

struct AttemptError {
  std::string message;
  std::optional<capture::FailureKind> kind{};
  uint64_t lost_samples = 0;
  bool no_data = false;
  bool source_before_first_chunk = false;
  std::string source_message{};
  bool device_lost = false;

  bool isRetryable() const;
};

std::string describeLostStart(const AttemptError& error, uint64_t inactivity_timeout_ms);

}
