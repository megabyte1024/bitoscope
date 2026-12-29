/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "block_conditions.h"
#include "bound_row.h"
#include "item_lanes.h"
#include "kept_lines.h"
#include "source_news.h"
#include "step_ways.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

inline constexpr size_t kMostKeptBytes = size_t{64} << 20;

size_t mostKeptBytes(const BoundRow& row, uint64_t keptLineSamples = 0);

class RowEngine {
 public:
  static constexpr uint64_t kWindowUnitSamples = 64;

  static std::expected<RowEngine, std::string> create(BoundRow row, size_t mostKeptBytes = kMostKeptBytes,
                                                      uint64_t lagSamples = 0);

  std::span<const uint32_t> lines() const { return row_.lines(); }
  struct LastStepWords {
    uint64_t firstSample = 0;
    std::span<const words::Word> words;
    uint64_t samples = 0;
  };
  using Completed = std::function<void(const LastStepWords&)>;
  using News = std::span<const trigger_items::SourceNews>;

  void armFrom(uint64_t sample) { armedFrom_ = sample; }
  std::expected<std::optional<uint64_t>, Problem> scan(std::span<const std::span<const uint8_t>> lines,
                                                       uint64_t firstSample, uint64_t samples, News news = {});
  std::expected<std::optional<uint64_t>, Problem> hear(News news);
  std::expected<void, Problem> scanAll(std::span<const std::span<const uint8_t>> lines, uint64_t firstSample,
                                       uint64_t samples, const Completed& completed, News news = {});
  std::span<const uint64_t> reached() const { return reached_; }
  uint64_t knownTo() const { return samples_; }
  std::string slowestDecoder() const { return row_.sources.empty() ? std::string() : lanes_.slowestName(); }
  size_t keptBytes() const;

 private:
  friend size_t mostKeptBytes(const BoundRow& row, uint64_t keptLineSamples);

  class StepState {
   public:
    StepState(const BoundStep& step, bool isFirst, BlockConditions& conditions, ItemLanes& lanes);

    bool step(BlockConditions& conditions, const ItemLanes& lanes, uint64_t base, words::Words before, bool anyBefore,
              words::OutWords out);
    size_t keptBytes() const;
    std::vector<ConditionId> everyEvent() const;
    bool keepsNothing() const;
    bool forgotNeededStart() const;

   private:
    words::Word stepDecoded(const ItemLanes& lanes, const Block& block, words::OutWords out);
    bool open() const;

    bool isFirst_;
    std::optional<ConditionId> broken_;
    StepWays ways_;
    std::vector<Way> begun_;
    bool asleep_ = false;
  };

  struct Completions {
    BlockWords words;
    bool any = false;
  };

  using PartOfWord = std::array<uint8_t, sizeof(words::Word)>;

  RowEngine(BoundRow row, size_t mostKeptBytes, uint64_t lagSamples);

  using Lines = std::span<const std::span<const uint8_t>>;
  using Found = std::expected<std::optional<uint64_t>, Problem>;

  std::optional<Problem> refusal(Lines lines, uint64_t firstSample, uint64_t samples) const;
  Found goOn(Lines lines, uint64_t samples, News news);
  Found scanUpToSources(Lines lines, uint64_t samples, News news);
  Found scanTo(uint64_t end, Lines lines, uint64_t samples);
  std::optional<Problem> behind() const;
  Problem slowestIsBehind(uint64_t samples) const;
  uint64_t evaluableTo(uint64_t given, uint64_t windowSamples) const;
  size_t eventBytes() const;
  Found scanWindow(Lines lines, uint64_t samples);
  void usePartOfWord(Lines lines, uint64_t from);
  void carryLastSamples();
  Found scanBlock(size_t firstWord, uint64_t samples);
  std::optional<uint64_t> completionIn(size_t firstWord, uint64_t samples);
  void runSteps(size_t words);
  std::optional<uint64_t> takeCompletions(std::span<const words::Word> completions, uint64_t samples);
  Problem givesUp();
  Problem tooManyEvents(size_t step);
  void letGo();

  BoundRow row_;
  size_t mostKeptBytes_;
  uint64_t lagSamples_;
  uint64_t armedFrom_ = 0;
  uint64_t given_ = 0;
  uint64_t samples_ = 0;
  const Completed* completed_ = nullptr;
  bool done_ = false;
  std::optional<std::string> failure_;
  std::optional<size_t> stepThatForgot_;
  BlockConditions conditions_;
  ItemLanes lanes_;
  KeptLines keptLines_;
  std::vector<StepState> steps_;
  std::optional<ConditionId> everyEvent_;
  std::vector<Completions> completions_;
  std::vector<words::LineBytes> blockLines_;
  std::vector<PartOfWord> partOfWord_;
  std::vector<uint64_t> reached_;
};

}
