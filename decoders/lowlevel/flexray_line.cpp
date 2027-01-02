/*
 * SPDX-License-Identifier: MIT
 */

#include "flexray_line.h"

#include <algorithm>
#include <span>

#include "native_flexray.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using F = NativeFlexray;

constexpr uint64_t kHalfBitsOfIdle = 21;
constexpr uint64_t kMostTssBits = 16;
constexpr uint64_t kHalfBitsBehindTss = 7;
constexpr uint64_t kLeastSymbolBits = 29;
constexpr uint64_t kMostSymbolBits = 99;
constexpr uint64_t kMostElementBits = 6'700;
constexpr uint64_t kLateBits = 7'100;
constexpr size_t kMostEdges = 3'000;

struct WakeupLimits {
  uint64_t bitRate = 0;
  uint64_t leastLow = 0;
  uint64_t mostLow = 0;
  uint64_t leastIdle = 0;
  uint64_t window = 0;
};

constexpr WakeupLimits kWakeupLimits[] = {
    {10'000'000, 46, 90, 59, 301}, {5'000'000, 23, 45, 29, 151}, {2'500'000, 11, 22, 14, 76}};

}

FlexrayTiming::FlexrayTiming(uint64_t sampleRateMilliHz, uint64_t bitRate)
    : clock{(sampleRateMilliHz << FlexrayBitClock::kFractionBits) / (bitRate * 1000)} {
  idle = clock.samples(kHalfBitsOfIdle) + 1;
  longestLow = clock.samples(2 * (kMostSymbolBits + 1));
  longestElement = clock.samples(2 * kMostElementBits);
  const auto& wake = *std::ranges::find(kWakeupLimits, bitRate, &WakeupLimits::bitRate);
  wakeLeastBits = wake.leastLow;
  wakeMostBits = wake.mostLow;
  wakeIdleBits = wake.leastIdle;
  wakeWindowBits = wake.window;
}

uint64_t FlexrayTiming::lateSamples() const { return clock.samples(2 * kLateBits); }

void FlexrayLine::start(bool level) {
  level_ = level;
  if (level) highSince_ = 0;
}

void FlexrayLine::edge(uint64_t at, bool level) {
  advance(at);
  if (!edges_.empty()) {
    edges_.push_back(at);
  } else if (!level && highSince_ && at - *highSince_ >= timing_.idle) {
    edges_.push_back(at);
  }
  level_ = level;
  if (level) highSince_ = at;
  if (edges_.size() >= kMostEdges) close(at + 1, FlexrayClosed::tooLong);
}

void FlexrayLine::advance(uint64_t position) {
  if (!edges_.empty()) {
    const uint64_t limit = edges_.front() + (edges_.size() == 1 ? timing_.longestLow : timing_.longestElement);
    if (level_ && *highSince_ + timing_.idle <= (std::min)(position, limit)) {
      close(*highSince_ + timing_.idle, FlexrayClosed::byIdle);
    } else if (position >= limit) {
      close(limit, FlexrayClosed::tooLong);
    }
  }
  if (edges_.empty() && wakeup_ &&
      position >= wakeup_->begin + timing_.clock.samples(2 * (timing_.wakeWindowBits + 1)) + timing_.idle) {
    settleWakeup();
  }
}

void FlexrayLine::close(uint64_t known, FlexrayClosed closed) {
  std::span<const uint64_t> edges = edges_;
  while (edges.size() >= 2 && timing_.clock.bitsIn(edges[1] - edges[0]) == 0) edges = edges.subspan(2);
  if (!edges.empty()) readElement({edges, known, closed});
  edges_.clear();
}

void FlexrayLine::readElement(const FlexrayElement& element) {
  const auto edges = element.edges;
  if (edges.size() == 1) {
    settleWakeup();
    const bool cut = element.closed == FlexrayClosed::byCaptureEnd;
    tell(edges[0], element.known, F::kRowErrors, cut ? F::kClassFrameCut : F::kClassLineLow);
    return;
  }
  const bool mayBeTss = timing_.clock.bitsIn(edges[1] - edges[0]) <= kMostTssBits;
  const uint64_t behindTss = timing_.clock.samples(kHalfBitsBehindTss);
  if (mayBeTss && edges.size() >= 3 && edges[2] - edges[1] <= behindTss) {
    settleWakeup();
    sink_(*this, readFlexrayFrame(timing_.clock, setup_, element));
  } else if (mayBeTss && edges.size() == 2 && element.closed == FlexrayClosed::byCaptureEnd &&
             element.known - edges[1] < behindTss) {
    settleWakeup();
    tell(edges[0], element.known, F::kRowErrors, F::kClassFrameCut);
  } else if (edges.size() == 2) {
    lowPulse(edges[0], edges[1]);
  } else {
    settleWakeup();
    tell(edges[0], edges[1], F::kRowErrors, F::kClassWrongFrameStart);
  }
}

void FlexrayLine::lowPulse(uint64_t begin, uint64_t end) {
  const uint64_t bits = timing_.clock.bitsIn(end - begin);
  const bool shaped = bits >= timing_.wakeLeastBits && bits <= timing_.wakeMostBits;
  const bool pairs = shaped && wakeup_ && timing_.clock.bitsIn(begin - wakeup_->end) >= timing_.wakeIdleBits &&
                     timing_.clock.bitsIn(end - wakeup_->begin) <= timing_.wakeWindowBits;
  if (pairs) {
    if (!wakeup_->told) tell(wakeup_->begin, wakeup_->end, F::kRowSymbols, F::kClassWakeupSymbol);
    tell(begin, end, F::kRowSymbols, F::kClassWakeupSymbol);
    wakeup_ = LowPulse{begin, end, true};
    return;
  }
  settleWakeup();
  if (shaped) {
    wakeup_ = LowPulse{begin, end, false};
  } else {
    tellAlone(begin, end);
  }
}

void FlexrayLine::tellAlone(uint64_t begin, uint64_t end) {
  const uint64_t bits = timing_.clock.bitsIn(end - begin);
  if (bits >= kLeastSymbolBits && bits <= kMostSymbolBits) {
    tell(begin, end, F::kRowSymbols, F::kClassCasOrMts);
  } else {
    tell(begin, end, F::kRowErrors, bits > kMostSymbolBits ? F::kClassLineLow : F::kClassWrongFrameStart);
  }
}

void FlexrayLine::settleWakeup() {
  if (wakeup_ && !wakeup_->told) tellAlone(wakeup_->begin, wakeup_->end);
  wakeup_.reset();
}

void FlexrayLine::tell(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls) {
  sink_(*this, {.marks = {{begin, end, row, cls}}});
}

uint64_t FlexrayLine::oldestOpenAt(uint64_t position) {
  advance(position);
  uint64_t oldest = edges_.empty() ? position : edges_.front();
  if (wakeup_ && !wakeup_->told) oldest = (std::min)(oldest, wakeup_->begin);
  return oldest;
}

void FlexrayLine::finish(uint64_t samples) {
  advance(samples);
  if (!edges_.empty()) close(samples, FlexrayClosed::byCaptureEnd);
  settleWakeup();
}

}
