/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>

namespace bitoscope::decode {

class AnnotationMemory;

inline constexpr std::uint64_t kMostWaitingBytes = std::uint64_t{4} << 20;

struct JobWatch {
  std::stop_token cancel;
  std::stop_token end_program;
  std::function<void(const std::optional<std::string>& refusal)> on_checked;
  std::chrono::milliseconds cancel_grace{2000};
  AnnotationMemory* memory = nullptr;
  std::uint64_t most_waiting_bytes = kMostWaitingBytes;
};

}
