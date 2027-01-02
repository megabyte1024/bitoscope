/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "trace_byte.h"

namespace bitoscope::decoders_lowlevel {

inline constexpr uint64_t kSwoSlowestBitRate = 10'000;
inline constexpr uint64_t kSwoSamplesFraction = 65'536;

inline uint64_t swoWholeSamples(uint64_t times65536) { return times65536 / kSwoSamplesFraction; }

class SwoSink {
 public:
  virtual ~SwoSink() = default;
  virtual void rests(uint64_t from) = 0;
  virtual void bitTime(uint64_t samplesTimes65536) = 0;
  virtual void byte(const TraceByte& byte) = 0;
  virtual void lineError(uint32_t cls, uint64_t begin, uint64_t end) = 0;
};

class SwoReader {
 public:
  virtual ~SwoReader() = default;
  virtual void start(bool level) = 0;
  virtual void edge(uint64_t at, bool level) = 0;
  virtual void advance(uint64_t position) = 0;
  virtual void finish(uint64_t samples) = 0;
  virtual uint64_t oldestOpen() const = 0;
  virtual uint64_t restingUntil(uint64_t position) const = 0;
};

class HeldItem {
 public:
  explicit HeldItem(SwoSink& sink) : sink_(sink) {}

  void byte(const TraceByte& byte) { byte_ = byte; }
  void error(uint32_t cls, uint64_t begin, uint64_t end);
  void release(uint64_t notLaterThan);
  void releaseIfOver(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  struct Error {
    uint32_t cls = 0;
    uint64_t begin = 0;
    uint64_t end = 0;
  };

  SwoSink& sink_;
  std::optional<TraceByte> byte_{};
  std::optional<Error> error_{};
};

}
