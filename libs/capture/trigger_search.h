/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "capture_plan.h"
#include "item_source.h"
#include "reached_text.h"
#include "row_engine.h"
#include "run_window.h"
#include "sample_window.h"
#include "trigger_request.h"

namespace bitoscope::capture {

struct TriggerSearchSetup {
  std::span<const uint32_t> device_channels;
  std::vector<std::shared_ptr<trigger_items::ItemSource>> sources;
  uint64_t lag_samples = 0;
  std::optional<size_t> kept_bytes_for_test;
};

class TriggerSearch {
 public:
  using Found = std::expected<std::optional<uint64_t>, trigger_row::Problem>;

  static std::expected<TriggerSearch, std::string> create(const trigger::TriggerRequest& request, TriggerSearchSetup setup,
                                                          const CapturePlan& plan);

  uint64_t historySamples() const { return history_samples_; }

  void begin(uint64_t now_ms) { began_ms_ = now_ms; }
  uint64_t searchedMs(uint64_t now_ms) const;
  bool timeIsOver(uint64_t now_ms) const;

  Found scan(const host::WindowLease& window);
  Found hearSources();

  std::expected<host::WindowLease, std::string> linesOf(const RunWindow& window);

  bool fired() const { return fired_; }
  void fire();

  uint64_t scannedTo() const { return scanned_to_; }
  uint64_t knownTo() const { return engine_.knownTo(); }
  std::span<const uint64_t> reached() const { return engine_.reached(); }
  trigger_row::StepCounts counts() const { return trigger_row::stepCounts(engine_.reached()); }

  bool usedSources() const { return sources_used_; }
  bool hasSources() const { return !sources_.empty(); }
  void letSourcesGo();

  void askForLastWord(uint64_t now_ms);
  bool askedForLastWord() const { return last_word_due_ms_.has_value(); }
  bool awaitsAnswerUpTo(uint64_t sample, uint64_t now_ms);
  bool awaitsEndOfSources(uint64_t now_ms) const;

  void leaveUnanswered(std::string why) { unanswered_ = std::move(why); }
  const std::optional<std::string>& unanswered() const { return unanswered_; }
  const std::optional<std::string>& toldAfterEnd() const { return told_after_end_; }

 private:
  TriggerSearch(trigger_row::RowEngine engine, std::vector<std::shared_ptr<trigger_items::ItemSource>> sources,
                const CapturePlan& plan, uint64_t history_samples, uint64_t timeout_s);

  void giveToSources(const host::WindowLease& window);
  std::span<const trigger_items::SourceNews> takeFromSources();

  trigger_row::RowEngine engine_;
  std::vector<std::span<const uint8_t>> engine_lines_;
  std::vector<std::shared_ptr<trigger_items::ItemSource>> sources_;
  std::vector<std::vector<std::span<const uint8_t>>> source_lines_;
  std::vector<trigger_items::SourceNews> source_news_;
  std::vector<uint32_t> lines_read_;
  std::unique_ptr<host::WindowPool> unpacked_lines_;
  CapturePlan plan_;
  uint64_t history_samples_ = 0;
  uint64_t timeout_s_ = 0;
  std::optional<uint64_t> began_ms_;
  uint64_t scanned_to_ = 0;
  bool fired_ = false;
  bool sources_used_ = false;
  std::optional<uint64_t> last_word_due_ms_;
  uint64_t sources_ended_at_ = 0;
  std::optional<std::string> unanswered_;
  std::optional<std::string> told_after_end_;
};

}
