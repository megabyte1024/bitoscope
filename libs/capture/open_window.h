/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>

namespace bitoscope::capture {

class OpenWindow {
 public:
  OpenWindow(uint64_t first_sample, uint32_t channels, uint32_t most_samples);

  uint64_t heldBytes() const { return held_bytes_; }
  uint64_t firstSample() const { return first_sample_; }
  uint32_t samples() const { return samples_.load(std::memory_order_acquire); }
  uint64_t endSample() const { return first_sample_ + samples(); }

  std::span<uint8_t> roomAfter(uint32_t channel, uint32_t filled_samples, uint32_t samples);
  void filled(uint32_t samples) { samples_.store(samples, std::memory_order_release); }

  std::span<const uint8_t> bytes(uint32_t channel, uint32_t samples) const;

 private:
  uint64_t first_sample_;
  uint64_t stride_;
  uint64_t held_bytes_;
  std::atomic<uint32_t> samples_{0};
  std::unique_ptr<uint8_t[]> bytes_;
};

class OpenWindowSlot {
 public:
  std::shared_ptr<const OpenWindow> now() const {
    const std::lock_guard lock(mutex_);
    return window_;
  }
  void set(std::shared_ptr<const OpenWindow> window) {
    const std::lock_guard lock(mutex_);
    window_.swap(window);
  }

 private:
  mutable std::mutex mutex_;
  std::shared_ptr<const OpenWindow> window_;
};

}
