/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "cec_commands.h"

namespace bitoscope::decoders_lowlevel {

class CecFrames {
 public:
  CecFrames(uint64_t retryWithin, plugin::Annotations& out) : retryWithin_(retryWithin), out_(out) {}
  CecFrames(const CecFrames&) = delete;
  CecFrames& operator=(const CecFrames&) = delete;

  void begin(uint64_t at);
  void bit(uint64_t begin, uint64_t end, bool value);
  void cut();
  void fail();
  void error(uint64_t begin, uint64_t end, CecClass cls);
  bool nextBitIsLast() const { return bits_ % kBlockBits == kBlockBits - 1 && eom_; }
  bool isComplete() const { return isComplete_; }

 private:
  static constexpr size_t kBlockBits = 10;

  void block();
  void acknowledge(uint64_t begin, uint64_t end, bool value);
  void message(uint64_t end);
  bool isRetry() const;
  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value);
  void text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words);

  const uint64_t retryWithin_;
  plugin::Annotations& out_;
  std::vector<uint8_t> bytes_{};
  std::vector<uint8_t> failedBytes_{};
  uint64_t failedLastBit_ = 0;
  uint64_t begin_ = 0;
  uint64_t blockBegin_ = 0;
  uint64_t end_ = 0;
  uint64_t lastBit_ = 0;
  size_t bits_ = 0;
  uint8_t byte_ = 0;
  bool eom_ = false;
  bool isBroadcast_ = false;
  bool isRefused_ = false;
  bool isComplete_ = false;
};

}
