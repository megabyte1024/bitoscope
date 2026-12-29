/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "bulk_ring.h"
#include "decoder_plugin_client.h"

namespace bitoscope::decoder_host {

inline constexpr uint64_t kEndlessSamples = (uint64_t{1} << 53) - 1;
inline constexpr std::chrono::milliseconds kLinesWait{2};
inline constexpr uint64_t kQuietCellSamples = 4096;

struct TriggerLinesPlan {
  uint32_t lines = 0;
  uint64_t sample_rate_milli_hz = 0;
  uint32_t samples_per_window = 0;
};

std::expected<uint64_t, std::string> triggerLinesBytes(const TriggerLinesPlan& plan);

DecodeJobOptions triggerJobOptions(const TriggerLinesPlan& plan);

enum class LinesRefusal {
  Behind,
  NotNext,
  PartOfByte,
  WrongShape,
};

class TriggerLines {
 public:
  static std::expected<TriggerLines, std::string> create(const TriggerLinesPlan& plan);

  TriggerLines(TriggerLines&&) noexcept = default;
  TriggerLines& operator=(TriggerLines&&) = delete;
  ~TriggerLines();

  std::expected<void, LinesRefusal> give(std::span<const std::span<const uint8_t>> lines, uint64_t first_sample,
                                         uint64_t samples);
  void end();

  FeedFunction feed(std::function<bool()> hold_while = {}) const;

  std::optional<uint64_t> firstSample() const;
  uint64_t givenSamples() const;
  uint64_t waitingSamples() const;
  uint64_t silentMs() const;
  std::string refusalText(LinesRefusal refusal) const;

 private:
  struct Queue;
  explicit TriggerLines(std::shared_ptr<Queue> queue);

  std::shared_ptr<Queue> queue_;
};

}
