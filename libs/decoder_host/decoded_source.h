/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include "source_maker.h"
#include "stack_job.h"
#include "stacked_decoders.h"

namespace bitoscope::decoder_host {

inline constexpr std::chrono::milliseconds kSourceCancelLimit{250};

std::expected<trigger_items::SourceNeeds, std::string> leastSourceNeeds(const TriggerLinesPlan& plan);

class SourceWorker;

class DecodedSource final : public trigger_items::StartableSource {
 public:
  ~DecodedSource() override;
  DecodedSource(const DecodedSource&) = delete;
  DecodedSource& operator=(const DecodedSource&) = delete;

  std::expected<bool, std::string> waitChecked(std::chrono::milliseconds atMost) override;
  trigger_items::SourceNeeds needs() const override { return needs_; }
  uint64_t historySamples() const { return needs_.historySamples; }
  uint64_t memoryBytes() const { return needs_.memoryBytes; }

  void start() override;
  std::expected<bool, std::string> waitStarted(std::chrono::milliseconds atMost) override;

  std::span<const uint32_t> places() const override { return places_; }
  void give(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample, uint64_t samples) override;
  trigger_items::SourceNews take() override;
  void end() override;

  void letGo() override;

 private:
  friend class SourceWorker;
  struct Work;

  DecodedSource(SourceWorker& worker, Work& work, size_t decoder);
  std::expected<bool, std::string> waitFor(std::chrono::milliseconds atMost, StackJob::Reached what);

  SourceWorker& worker_;
  Work* work_;
  size_t decoder_;
  bool started_ = false;
  std::vector<uint32_t> places_;
  trigger_items::SourceNeeds needs_;
  uint64_t given_ = 0;
  uint64_t given_at_mark_ = 0;
  uint64_t told_ = 0;
  uint64_t known_to_ = 0;
  uint64_t later_begin_ = 0;
  std::optional<std::string> failure_;
  std::optional<std::string> told_after_end_;
};

class SourceWorker {
 public:
  SourceWorker();
  ~SourceWorker();
  SourceWorker(const SourceWorker&) = delete;
  SourceWorker& operator=(const SourceWorker&) = delete;

  std::vector<std::unique_ptr<DecodedSource>> askStack(StackRequest request);
  size_t leaving() const;
  uint64_t leavingBytes() const;

 private:
  friend class DecodedSource;
  using Clock = std::chrono::steady_clock;
  using Works = std::list<std::unique_ptr<DecodedSource::Work>>;

  void letGo(DecodedSource::Work& work);
  void serve();
  Works::iterator freeWork(Works::iterator at, std::unique_lock<std::mutex>& lock);

  mutable std::mutex mutex_;
  std::condition_variable wake_;
  bool changed_ = false;
  bool ending_ = false;
  Works works_;
  std::thread thread_;
};

}
