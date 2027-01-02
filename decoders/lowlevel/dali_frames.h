/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "dali_commands.h"

namespace bitoscope::decoders_lowlevel {

struct DaliTimes {
  explicit DaliTimes(uint64_t rateMilliHz);

  uint64_t shortestHalf = 0;
  uint64_t longestHalf = 0;
  uint64_t longestDouble = 0;
  uint64_t rest = 0;
  uint64_t answerWithin = 0;
  uint64_t powerDown = 0;
  uint64_t repeatWithin = 0;
  uint64_t lateness = 0;
};

struct DaliBit {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool value = false;
};

struct DaliFrame {
  std::vector<DaliBit> bits{};
  uint64_t lastRise = 0;

  uint64_t begin() const { return bits.front().begin; }
  uint64_t end() const { return bits.back().end; }
  size_t dataBits() const { return bits.size() - 1; }
  uint64_t number(size_t first, size_t count) const;
};

class DaliFrames {
 public:
  DaliFrames(const DaliTimes& times, plugin::Annotations& out) : times_(times), out_(out) {}
  DaliFrames(const DaliFrames&) = delete;
  DaliFrames& operator=(const DaliFrames&) = delete;

  void take(const DaliFrame& frame);
  void showBits(const DaliFrame& frame);
  void wrongCode(uint64_t begin, uint64_t end);
  void powerDown(uint64_t begin);
  void tooLong(uint64_t begin, uint64_t end);
  void advance(uint64_t position);
  uint64_t oldestOpenAt(uint64_t oldest) const;

 private:
  struct Repeat {
    uint64_t end = 0;
    uint64_t data = 0;
    size_t bits = 0;
    DaliSaid said{};
    bool mayHaveCopyBeforeCapture = false;
  };

  struct Query {
    uint64_t end = 0;
    uint64_t deadline = 0;
    DaliReads reads = DaliReads::nothing;
  };

  void forget();
  void answer(const DaliFrame& frame, DaliReads reads);
  void gearFrame(const DaliFrame& frame, std::optional<uint8_t> type, const std::optional<Repeat>& first);
  void deviceFrame(const DaliFrame& frame, const std::optional<Repeat>& first);
  void eventFrame(const DaliFrame& frame);
  void command(const DaliFrame& frame, const DaliSaid& said, bool isRepeat);
  void field(const DaliFrame& frame, size_t first, size_t count, DaliClass cls, uint64_t value);
  void text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words);
  void error(uint64_t begin, uint64_t end, DaliClass cls);
  void notSentTwice(uint64_t end);

  const DaliTimes times_;
  plugin::Annotations& out_;
  std::optional<Repeat> repeat_{};
  std::optional<Query> query_{};
  std::optional<uint8_t> enabled_{};
};

}
