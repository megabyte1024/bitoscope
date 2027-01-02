/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

#include "swo_line.h"

namespace bitoscope::decoders_lowlevel {

struct SwoManchesterErrors {
  uint32_t wrongCode = 0;
  uint32_t incompleteByte = 0;
};

class SwoManchester final : public SwoReader {
 public:
  SwoManchester(SwoSink& sink, uint64_t givenBitTimes65536, uint64_t sampleRateMilliHz,
                const SwoManchesterErrors& errors)
      : sink_(sink), held_(sink), given_(givenBitTimes65536),
        longestStart_(sampleRateMilliHz / 1000 / kSwoSlowestBitRate + 1), errors_(errors) {}
  SwoManchester(const SwoManchester&) = delete;
  SwoManchester& operator=(const SwoManchester&) = delete;

  void start(bool level) override;
  void edge(uint64_t at, bool level) override;
  void advance(uint64_t position) override;
  void finish(uint64_t samples) override;
  uint64_t oldestOpen() const override;
  uint64_t restingUntil(uint64_t position) const override;

 private:
  enum class State : uint8_t { idle, startHigh, startLow, bits };

  uint64_t deadline() const;
  int64_t shiftOf(bool levelAfterEdge) const { return levelAfterEdge ? 0 : difference_; }
  void startFalls(uint64_t at);
  uint64_t bitOfStart(uint64_t high, uint64_t low) const;
  void startRises(uint64_t at);
  void bitEdge(uint64_t at, bool level);
  void addBit(uint64_t mid, bool one);
  void endPacket();
  void fail(uint64_t at);
  bool isTrusted(uint64_t restNeeded) const;

  SwoSink& sink_;
  HeldItem held_;
  uint64_t given_;
  uint64_t longestStart_;
  SwoManchesterErrors errors_;

  State state_ = State::idle;
  bool level_ = false;
  bool inStep_ = false;
  bool trusted_ = false;
  uint64_t lowSince_ = 0;
  uint64_t restBefore_ = 0;
  uint64_t begin_ = 0;
  uint64_t fall_ = 0;
  uint64_t bit_ = 0;
  uint64_t lastBit_ = 0;
  uint64_t lastMid_ = 0;
  int64_t midShift_ = 0;
  int64_t difference_ = 0;
  bool boundary_ = false;
  uint32_t count_ = 0;
  uint8_t value_ = 0;
  uint64_t byteBegin_ = 0;
  uint64_t bytesEnd_ = 0;
};

}
