/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "decoder_plugin_client.h"
#include "item_rule.h"
#include "stacked_decoders.h"
#include "trigger_lines.h"

namespace bitoscope::decoder_host {

class LentProgram;

inline constexpr uint64_t kItemQueueBytes = uint64_t{8} * 1024 * 1024;

uint64_t leastRingBytes(const TriggerLinesPlan& plan);

class StackJob {
 public:
  enum class Reached { Checked, Started };
  struct Given {
    uint64_t first_sample = 0;
    uint64_t samples = 0;
  };
  struct News {
    std::vector<trigger_items::DecodedItem> items;
    uint64_t told = 0;
    uint64_t later_items_begin_at = 0;
    std::optional<std::string> failure;
    std::optional<std::string> told_after_end;
  };

  explicit StackJob(StackRequest request);
  ~StackJob();
  StackJob(const StackJob&) = delete;
  StackJob& operator=(const StackJob&) = delete;

  std::vector<size_t> tops() const;
  std::vector<uint32_t> places(size_t top) const;
  uint32_t samplesPerWindow() const { return request_.samples_per_window; }
  uint64_t lagSamples() const;

  void run();
  void couldNotStart(const std::exception& why) { threadRefused(*stages_.front(), why); }
  void start();
  void cancel() { cancel_.request_stop(); }
  void endPrograms() { end_programs_.request_stop(); }
  void freeLines();
  uint64_t bytesTaken() const { return bytes_taken_.load(); }

  std::expected<bool, std::string> wait(std::chrono::milliseconds at_most, Reached what);
  uint64_t historySamples(size_t top) const;
  uint64_t memoryBytes(size_t top) const;

  std::expected<void, std::string> give(size_t top, std::span<const std::span<const uint8_t>> lines,
                                        uint64_t first_sample, uint64_t samples, uint64_t given_before);
  void endLines(size_t top);
  Given given(size_t top) const;
  std::optional<News> tryTake(size_t top);
  void stopListening(size_t top);

  std::string notStartedText(size_t top) const;
  std::string behindText(size_t top, uint64_t given_since_mark) const;

 private:
  struct Stage;
  using Done = std::expected<void, std::string>;

  Stage& stageAt(size_t decoder);
  const Stage& stageAt(size_t decoder) const;
  void runStage(Stage& stage);
  Done job(Stage& stage);
  Done check(Stage& stage, LentProgram& program);
  std::optional<StackProblem> addUpLateness();
  Done decode(Stage& stage, LentProgram& program);
  void accepted(Stage& stage);
  void fail(const Stage& stage, std::string text);
  void threadRefused(const Stage& stage, const std::exception& why);
  template <class Tell>
  bool hear(Stage& stage, const Tell& tell);
  uint64_t mostGiven(const Stage& stage) const;
  uint64_t behindBy(const Stage& stage) const;
  const Stage& slowest(size_t top) const;

  const StackRequest request_;
  std::optional<StackProblem> problem_;
  std::vector<std::unique_ptr<Stage>> stages_;
  std::stop_source cancel_;
  std::stop_source end_programs_;
  std::atomic<uint64_t> bytes_taken_{0};

  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  size_t unchecked_ = 0;
  size_t not_started_ = 0;
  bool checked_ = false;
  bool may_start_ = false;
  std::optional<std::string> failure_;
};

}
