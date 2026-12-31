/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <expected>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "measured_text.h"
#include "mul_div.h"
#include "numbers_as_text.h"

namespace bitoscope::capture {

inline constexpr uint32_t kSamplesPerWindow = 1'048'576;
inline constexpr uint32_t kMaxChannels = 32;

inline constexpr uint64_t kFastestRateMilliHz = 1'000'000'000'000'000;
inline constexpr uint64_t kLongestCaptureSeconds = 9'223'372;
inline constexpr uint64_t kLongestCaptureDays = kLongestCaptureSeconds / 86'400;
static_assert(kLongestCaptureSeconds == std::numeric_limits<int64_t>::max() / 1'000'000'000'000,
              "times are held as picoseconds in 64 bits with sign");

constexpr uint64_t longestCaptureSamples(uint64_t sample_rate_milli_hz) {
  const uint64_t rate = (std::min)(sample_rate_milli_hz, kFastestRateMilliHz);
  return rate / 1'000 * kLongestCaptureSeconds + rate % 1'000 * kLongestCaptureSeconds / 1'000;
}

namespace plan_detail {

inline constexpr uint64_t kMaxU64 = std::numeric_limits<uint64_t>::max();

using display_text::withThousands;

inline std::string formatDuration(uint64_t samples, uint64_t milli_hz) {
  constexpr uint64_t kPicosecondsPerSecondTimesMilli = 1'000'000'000'000'000;
  constexpr uint64_t kMostSecondsInPicoseconds = kMaxU64 / 1'000'000'000'000;
  if (const uint64_t seconds = fixed_math::mulDivFloor(samples, 1'000, milli_hz); seconds >= kMostSecondsInPicoseconds) {
    return std::format("{} s", withThousands(seconds));
  }
  return measured_text::formatTime(fixed_math::mulDivFloor(samples, kPicosecondsPerSecondTimesMilli, milli_hz));
}

inline std::string formatSize(uint64_t bytes) {
  if (bytes == 1) return "1 byte";
  if (bytes < 1024) return std::format("{} bytes", bytes);
  struct Unit {
    uint64_t bytes;
    std::string_view name;
  };
  static constexpr Unit kUnits[] = {{1ULL << 40, "TiB"}, {1ULL << 30, "GiB"},
                                    {1ULL << 20, "MiB"}, {1ULL << 10, "KiB"}};
  for (const Unit& unit : kUnits) {
    if (bytes < unit.bytes && unit.bytes != (1ULL << 10)) continue;
    uint64_t whole = bytes / unit.bytes;
    const uint64_t remainder = bytes % unit.bytes;
    uint64_t tenths = (remainder * 10 + unit.bytes / 2) / unit.bytes;
    if (tenths == 10) {
      ++whole;
      tenths = 0;
    }
    return std::format("{}.{} {}", whole, tenths, unit.name);
  }
  return std::format("{} bytes", bytes);
}

}

class CapturePlan {
 public:
  uint32_t channels() const { return channels_; }
  uint64_t sampleRateMilliHz() const { return sample_rate_milli_hz_; }
  uint64_t totalSamples() const { return total_samples_; }
  uint32_t samplesPerWindow() const { return samples_per_window_; }
  uint32_t samplesPackedTogether() const { return samples_packed_together_; }
  uint64_t packedWindows() const {
    return total_samples_ / samples_packed_together_ + (total_samples_ % samples_packed_together_ != 0 ? 1 : 0);
  }

  uint64_t bytesPerChannel() const { return bytes_per_channel_; }
  uint64_t totalBytes() const { return total_bytes_; }
  uint64_t slots() const { return slots_; }

  uint64_t slotSamples(uint64_t index) const {
    if (index + 1 < slots_) return samples_per_window_;
    return total_samples_ - (slots_ - 1) * samples_per_window_;
  }

  uint64_t slotBytes(uint64_t index) const {
    return static_cast<uint64_t>(channels_) * ((slotSamples(index) + 7) / 8);
  }

  std::string describe() const {
    return std::format("{} {}, {}, {} = {} samples, {} uncompressed", channels_,
                       channels_ == 1 ? "channel" : "channels",
                       display_text::formatFrequency(sample_rate_milli_hz_),
                       plan_detail::formatDuration(total_samples_, sample_rate_milli_hz_),
                       plan_detail::withThousands(total_samples_),
                       plan_detail::formatSize(total_bytes_));
  }

 private:
  friend std::expected<CapturePlan, std::string> makeCapturePlan(uint32_t, uint64_t, uint64_t,
                                                                 uint32_t, uint32_t);

  uint32_t channels_ = 0;
  uint64_t sample_rate_milli_hz_ = 0;
  uint64_t total_samples_ = 0;
  uint32_t samples_per_window_ = 0;
  uint32_t samples_packed_together_ = 0;
  uint64_t bytes_per_channel_ = 0;
  uint64_t total_bytes_ = 0;
  uint64_t slots_ = 0;
};

inline std::expected<CapturePlan, std::string> makeCapturePlan(
    uint32_t channels, uint64_t sample_rate_milli_hz, uint64_t total_samples,
    uint32_t samples_per_window = kSamplesPerWindow, uint32_t samples_packed_together = 0) {
  if (channels == 0 || channels > kMaxChannels) {
    return std::unexpected(std::format("channel count must be 1 to {}, got {}", kMaxChannels,
                                       channels));
  }
  if (sample_rate_milli_hz == 0) return std::unexpected("sample rate must be positive");
  if (sample_rate_milli_hz > kFastestRateMilliHz) {
    return std::unexpected(std::format("sample rate must be at most {}, got {}",
                                       display_text::formatFrequency(kFastestRateMilliHz),
                                       display_text::formatFrequency(sample_rate_milli_hz)));
  }
  if (total_samples == 0) return std::unexpected("capture length must be at least one sample");
  if (samples_per_window == 0 || samples_per_window % 8 != 0) {
    return std::unexpected(std::format(
        "samples per window must be positive multiple of 8, got {}", samples_per_window));
  }
  if (samples_packed_together == 0) samples_packed_together = samples_per_window;
  if (samples_packed_together % samples_per_window != 0) {
    return std::unexpected(std::format("{} samples packed together are not whole windows of {} samples",
                                       samples_packed_together, samples_per_window));
  }
  if (const uint64_t longest = longestCaptureSamples(sample_rate_milli_hz); total_samples > longest) {
    return std::unexpected(std::format(
        "capture of {} samples at {} is longer than {} days: at this sample rate it can have at most {} samples",
        plan_detail::withThousands(total_samples), display_text::formatFrequency(sample_rate_milli_hz), kLongestCaptureDays,
        plan_detail::withThousands(longest)));
  }

  CapturePlan plan;
  plan.channels_ = channels;
  plan.sample_rate_milli_hz_ = sample_rate_milli_hz;
  plan.total_samples_ = total_samples;
  plan.samples_per_window_ = samples_per_window;
  plan.samples_packed_together_ = samples_packed_together;
  plan.bytes_per_channel_ = total_samples / 8 + (total_samples % 8 != 0 ? 1 : 0);
  if (plan.bytes_per_channel_ > plan_detail::kMaxU64 / channels) {
    return std::unexpected(std::format(
        "{} channels x {} samples needs {} bytes per channel, which overflows 64-bit byte "
        "count",
        channels, total_samples, plan.bytes_per_channel_));
  }
  plan.total_bytes_ = plan.bytes_per_channel_ * channels;
  plan.slots_ = total_samples / samples_per_window + (total_samples % samples_per_window != 0 ? 1 : 0);
  return plan;
}

constexpr uint64_t packPoolDepth(uint32_t pack_workers) { return uint64_t{pack_workers} * 2; }

inline uint64_t windowPoolBuffers(uint32_t pack_workers) {
  return 2 + packPoolDepth(pack_workers);
}

inline uint64_t windowPoolBytes(uint64_t num_buffers, uint32_t channels,
                                uint32_t samples_per_window) {
  const uint64_t bytes_per_channel = (static_cast<uint64_t>(samples_per_window) + 7) / 8;
  if (channels != 0 && bytes_per_channel > plan_detail::kMaxU64 / channels) {
    return plan_detail::kMaxU64;
  }
  const uint64_t per_buffer = bytes_per_channel * channels;
  if (num_buffers != 0 && per_buffer > plan_detail::kMaxU64 / num_buffers) {
    return plan_detail::kMaxU64;
  }
  return per_buffer * num_buffers;
}

constexpr uint64_t samplesHeldFromTrigger(uint64_t post, uint64_t lag) {
  return lag == 0 ? post : (std::max)(post, lag == plan_detail::kMaxU64 ? lag : lag + 1);
}

constexpr std::optional<uint64_t> triggeredPlanSamples(uint64_t pre, uint64_t post, uint64_t lag,
                                                       uint64_t samples_per_window) {
  const uint64_t from_trigger = samplesHeldFromTrigger(post, lag);
  if (pre > plan_detail::kMaxU64 - from_trigger) return std::nullopt;
  if (pre + from_trigger > plan_detail::kMaxU64 - samples_per_window) return std::nullopt;
  return pre + from_trigger + samples_per_window;
}

enum class TriggeredMemoryAnswer : uint8_t { kRun, kWarn, kRefuse };

struct TriggeredMemoryFit {
  TriggeredMemoryAnswer answer = TriggeredMemoryAnswer::kRefuse;
  uint64_t needed_samples = 0;
  uint64_t usable_samples = 0;
  uint64_t post_floor = 0;
};

constexpr TriggeredMemoryFit triggeredMemoryFit(uint64_t samples_floor, uint64_t pre,
                                                uint64_t post, uint32_t samples_per_window,
                                                uint64_t lag = 0) {
  const uint64_t w = samples_per_window == 0 ? 1 : samples_per_window;
  const auto add = [](uint64_t a, uint64_t b) {
    return a > plan_detail::kMaxU64 - b ? plan_detail::kMaxU64 : a + b;
  };
  const uint64_t plan_total = add(add(pre, samplesHeldFromTrigger(post, lag)), w);
  const uint64_t worst_end = plan_total - 1;
  const uint64_t usable =
      samples_floor >= plan_total ? plan_total : samples_floor / w * w;

  const uint64_t before_known = add(pre, lag);
  const uint64_t drain_windows = add(before_known / w + (before_known % w != 0 ? 1 : 0), 1);
  const uint64_t drain =
      drain_windows > plan_detail::kMaxU64 / w ? plan_detail::kMaxU64 : drain_windows * w;

  TriggeredMemoryFit fit;
  fit.usable_samples = usable;
  fit.needed_samples = drain < worst_end ? drain : worst_end;
  if (usable >= worst_end) {
    fit.answer = TriggeredMemoryAnswer::kRun;
    fit.post_floor = post;
  } else if (usable < fit.needed_samples) {
    fit.answer = TriggeredMemoryAnswer::kRefuse;
  } else {
    fit.answer = TriggeredMemoryAnswer::kWarn;
    fit.post_floor = usable - pre - (w - 1);
  }
  return fit;
}

}
