/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <thread>

namespace bitoscope::capture {

inline constexpr uint64_t kClearingPieceBytes = 2ULL << 20;

uint32_t defaultClearingWorkers(uint32_t hardware_threads);

class ClearingThreads {
 public:
  virtual ~ClearingThreads() = default;
  virtual std::thread start(std::function<void()> work) = 0;
};

class SystemClearingThreads final : public ClearingThreads {
 public:
  std::thread start(std::function<void()> work) override;
};

using EndAskedFn = std::function<bool()>;

bool clearBlocks(std::span<const std::span<uint8_t>> blocks, uint32_t workers, ClearingThreads& threads,
                 const EndAskedFn& end_asked = {});

bool commitBlocks(std::span<const std::span<uint8_t>> blocks, uint32_t workers, ClearingThreads& threads,
                  const EndAskedFn& end_asked = {});

}
