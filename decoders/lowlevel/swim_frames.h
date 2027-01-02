/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct SwimFrameTimes {
  uint64_t bitTimeout = 0;
  uint64_t operationTimeout = 0;
  uint64_t proofSpan = 0;
  uint64_t commandRest = 0;
};

struct SwimSpan {
  uint64_t begin = 0;
  uint64_t end = 0;
};

struct SwimBit {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool value = false;
  bool rested = false;
};

class SwimFrames {
 public:
  SwimFrames(const SwimFrameTimes& times, plugin::Annotations& out) : times_(times), out_(out) {}
  SwimFrames(const SwimFrames&) = delete;
  SwimFrames& operator=(const SwimFrames&) = delete;

  void bit(SwimBit bit);
  void cut(const SwimSpan& where);
  void broken(const SwimSpan& pulse);
  void advance(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  enum class Stage : uint8_t { command, count, addressExtended, addressHigh, addressLow, readData, writeData };

  static constexpr size_t kCommandBits = 6;
  static constexpr size_t kDataBits = 11;
  static constexpr size_t kProofBits = kCommandBits + 5 * kDataBits;

  void hunt(const SwimBit& bit);
  bool proves() const;
  void take(const SwimBit& bit);
  void frame();
  void command();
  void data();
  void accept(uint32_t value, const SwimSpan& where);
  void finishOperation(uint64_t end);
  void abandon(const SwimSpan& where);
  void error(const SwimSpan& where, uint32_t cls);
  void field(const SwimSpan& where, uint32_t cls, uint32_t value);
  size_t frameLength() const;

  const SwimFrameTimes times_;
  plugin::Annotations& out_;

  std::vector<SwimBit> bits_;
  uint64_t previousEnd_ = 0;
  bool synced_ = false;
  Stage stage_ = Stage::command;

  bool open_ = false;
  bool writing_ = false;
  uint64_t opBegin_ = 0;
  uint32_t count_ = 0;
  uint32_t address_ = 0;
  uint64_t addressBegin_ = 0;
  std::vector<uint8_t> data_;
  SwimSpan last_;
};

}
