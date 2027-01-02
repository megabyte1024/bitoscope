/*
 * SPDX-License-Identifier: MIT
 */

#include "swo_rate.h"

#include <algorithm>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kBitsOfFrame = 10;
constexpr uint64_t kShortestBitSamples = 2;
constexpr uint64_t kFittingNeeded = 12;
constexpr uint64_t kSingleBitsNeeded = 2;

uint64_t bitsIn(uint64_t interval, uint64_t bit) { return (interval * kSwoSamplesFraction + bit / 2) / bit; }

uint64_t averageBit(std::span<const uint64_t> edges, uint64_t bit, uint64_t most) {
  uint64_t samples = 0;
  uint64_t bits = 0;
  for (size_t i = 1; i < edges.size(); ++i) {
    const uint64_t interval = edges[i] - edges[i - 1];
    const uint64_t n = bitsIn(interval, bit);
    if (n < 1 || n > most) continue;
    samples += interval;
    bits += n;
  }
  return bits == 0 ? bit : samples * kSwoSamplesFraction / bits;
}

bool fits(std::span<const uint64_t> edges, uint64_t bit) {
  uint64_t inFrame = 0;
  uint64_t fitting = 0;
  uint64_t single = 0;
  for (size_t i = 1; i < edges.size(); ++i) {
    const uint64_t interval = edges[i] - edges[i - 1];
    const uint64_t n = bitsIn(interval, bit);
    if (n > kBitsOfFrame) continue;
    ++inFrame;
    const uint64_t got = interval * kSwoSamplesFraction;
    const uint64_t whole = n * bit;
    if ((got > whole ? got - whole : whole - got) > bit / 4 + kSwoSamplesFraction) continue;
    ++fitting;
    if (n == 1) ++single;
  }
  return fitting >= kFittingNeeded && single >= kSingleBitsNeeded && fitting * 10 >= inFrame * 9;
}

}

std::optional<uint64_t> swoBitTimeOf(std::span<const uint64_t> edges) {
  if (edges.size() < 2) return std::nullopt;
  uint64_t shortest = UINT64_MAX;
  for (size_t i = 1; i < edges.size(); ++i) shortest = (std::min)(shortest, edges[i] - edges[i - 1]);
  if (shortest < kShortestBitSamples) return std::nullopt;
  uint64_t bit = shortest * kSwoSamplesFraction + kSwoSamplesFraction / 2;
  for (const uint64_t most : {uint64_t{2}, uint64_t{5}, kBitsOfFrame}) bit = averageBit(edges, bit, most);
  return fits(edges, bit) ? std::optional(bit) : std::nullopt;
}

void SwoRateFinder::start(bool level) {
  level_ = level;
  levelBefore_ = level;
}

void SwoRateFinder::edge(uint64_t at, bool level) {
  if (found_) return uart_.edge(at, level);
  advance(at);
  if (found_) return uart_.edge(at, level);
  if (edges_.empty()) levelBefore_ = level_;
  level_ = level;
  edges_.push_back(at);
  if (edges_.size() > kIntervalsToDecide) decide();
}

void SwoRateFinder::advance(uint64_t position) {
  if (found_) return uart_.advance(position);
  if (edges_.empty()) return;
  if (edges_.size() > kFittingNeeded && position > edges_.back() + silence_) decide();
  if (!found_ && !edges_.empty() && position > edges_.front() + patience_) giveUp();
}

void SwoRateFinder::finish(uint64_t samples) {
  advance(samples);
  if (!found_ && !edges_.empty()) {
    decide();
    if (!found_) giveUp();
  }
  if (found_) uart_.finish(samples);
}

uint64_t SwoRateFinder::oldestOpen() const {
  if (found_) return uart_.oldestOpen();
  return edges_.empty() ? UINT64_MAX : edges_.front();
}

uint64_t SwoRateFinder::restingUntil(uint64_t position) const { return found_ ? uart_.restingUntil(position) : 0; }

void SwoRateFinder::decide() {
  const auto bit = swoBitTimeOf(edges_);
  if (!bit) {
    if (edges_.size() > kIntervalsToDecide) giveUp();
    return;
  }
  found_ = true;
  uart_.setBitTime(*bit);
  uart_.start(levelBefore_);
  bool level = levelBefore_;
  for (const uint64_t at : edges_) {
    level = !level;
    uart_.edge(at, level);
  }
  edges_ = {};
}

void SwoRateFinder::giveUp() {
  if (edges_.size() > 1) sink_.lineError(noRateClass_, edges_.front(), edges_.back());
  edges_.clear();
}

}
