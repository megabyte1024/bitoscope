/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <stop_token>
#include <vector>

#include "from_signal.h"
#include "row_search.h"

namespace bitoscope::gui_trigger {

class EdgeReader {
 public:
  using GoesOn = std::function<bool(const FoundEdge& edge)>;
  using Progress = std::function<void(uint64_t samples)>;

  EdgeReader(const trigger_row::LineSource& source, uint32_t place, std::stop_token stop);

  std::expected<bool, TakeRefusal> levelAt(uint64_t sample);
  std::expected<void, TakeRefusal> edges(uint64_t first, uint64_t last, const GoesOn& found,
                                         const Progress& progress = {});
  std::expected<std::optional<uint64_t>, TakeRefusal> lastEdgeUpTo(uint64_t sample);

 private:
  std::expected<void, TakeRefusal> load(uint64_t firstWord, uint64_t words);
  uint64_t wordsAtOnce(uint64_t firstWord) const;
  uint64_t wordAt(uint64_t word) const;
  uint64_t edgeWord(uint64_t word, std::optional<bool> highBefore) const;

  const trigger_row::LineSource& source_;
  uint32_t place_;
  std::stop_token stop_;
  std::vector<uint8_t> bytes_;
  uint64_t firstWord_ = 0;
};

}
