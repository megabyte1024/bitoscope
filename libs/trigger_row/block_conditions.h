/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include "row_spec.h"
#include "word_steps.h"

namespace bitoscope::trigger_row {

using words::BlockWords;
using ConditionId = size_t;

class BlockConditions {
 public:
  ConditionId holds(const Pattern& pattern);
  ConditionId begins(const Pattern& pattern);
  ConditionId ends(const Pattern& pattern);
  ConditionId edge(const LineEdge& edge);
  ConditionId anyEdgeOf(std::span<const LineId> lines);
  ConditionId anyEdgeWith(std::span<const LineEdge> edges, const Pattern& pattern);
  ConditionId allEdgesWith(std::span<const LineEdge> edges, const Pattern& pattern);
  ConditionId both(ConditionId one, ConditionId other);
  ConditionId broken(std::span<const LineLevel> during, std::span<const LineEdge> without);
  std::optional<ConditionId> anyOfSingleTests(std::span<const ConditionId> conditions);

  void startBlock(std::span<const words::LineBytes> lines, size_t firstWord, uint64_t base, size_t words);
  std::span<const words::Word> words(ConditionId id);

 private:
  struct Tests {
    words::Condition tests;
    words::StepCombine combine = words::StepCombine::kAnd;
    std::optional<BusValue> value;
    bool operator==(const Tests&) const = default;
  };
  struct Both {
    ConditionId one = 0;
    ConditionId other = 0;
    bool operator==(const Both&) const = default;
  };
  struct Change {
    ConditionId of = 0;
    bool begins = false;
    bool operator==(const Change&) const = default;
  };
  using Definition = std::variant<Tests, Both, Change>;

  static constexpr size_t kNeverAcrossPages = sizeof(BlockWords);
  static_assert(words::kSmallestPageBytes % kNeverAcrossPages == 0,
                "block of words that crosses page boundary takes twice as long to fill");

  struct Entry {
    Definition definition;
    bool ready = false;
    alignas(kNeverAcrossPages) BlockWords words{};
  };

  ConditionId add(Definition definition);
  ConditionId change(const Pattern& pattern, bool begins);
  void find(const Tests& tests, std::span<words::Word> out);
  void find(const Both& both, std::span<words::Word> out);
  void find(const Change& change, std::span<words::Word> out);
  bool heldBeforeBlock(const Tests& pattern) const;

  std::vector<Entry> entries_;
  std::span<const words::LineBytes> lines_;
  size_t firstWord_ = 0;
  uint64_t base_ = 0;
  size_t words_ = 0;
};

}
