/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "bound_row.h"
#include "row_engine.h"
#include "source_news.h"

namespace bitoscope::trigger_row {

inline constexpr uint64_t kMostPieceSamples = uint64_t{1} << 20;

class LineSource {
 public:
  virtual ~LineSource() = default;
  virtual uint64_t samples() const = 0;
  virtual uint64_t pieceSamples(uint64_t firstSample) const = 0;
  virtual std::expected<void, std::string> read(uint32_t place, uint64_t firstSample,
                                                std::span<uint8_t> packed) const = 0;
};

class StoredItems {
 public:
  virtual ~StoredItems() = default;
  virtual std::expected<trigger_items::SourceNews, std::string> itemsEndingIn(uint64_t firstSample,
                                                                              uint64_t samples) const = 0;
  virtual bool gone() const { return false; }
};

struct Matches {
  std::vector<uint64_t> samples;
  uint64_t found = 0;
  std::vector<uint64_t> reached;
};

struct FindMatchesOptions {
  size_t mostListed = 1'000'000;
  std::function<void(uint64_t samplesDone)> progress{};
  size_t mostKeptBytes = kMostKeptBytes;
  std::function<void(uint64_t sample)> match{};
  std::vector<const StoredItems*> items{};
};

std::expected<Matches, Problem> findMatches(const BoundRow& row, const LineSource& source,
                                            const FindMatchesOptions& options, std::stop_token stop);

}
