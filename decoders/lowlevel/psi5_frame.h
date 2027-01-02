/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "sent_serial.h"

namespace bitoscope::decoders_lowlevel {

struct Psi5Layout {
  explicit Psi5Layout(const plugin::DecodeJob& job);
  uint32_t payloadBits() const;
  uint32_t frameBits() const;

  uint32_t dataBits = 10;
  uint32_t dataBBits = 0;
  uint32_t statusBits = 0;
  uint32_t controlBits = 0;
  uint32_t messagingBits = 0;
  bool crc = false;
};

struct Psi5Slot {
  std::optional<uint64_t> pulse{};
  size_t number = 0;
};

struct Psi5Frame {
  uint64_t halfBit = 0;
  uint64_t previousEnd = 0;
  std::vector<uint8_t> bits{};
  std::vector<uint64_t> middles{};
  Psi5Slot slot{};

  uint64_t beginOf(size_t bit) const;
  uint64_t begin() const { return beginOf(0); }
  uint64_t endOf(size_t bit) const { return middles[bit] + halfBit; }
  uint64_t end() const { return endOf(bits.size() - 1); }
};

class Psi5Frames {
 public:
  Psi5Frames(const Psi5Layout& layout, uint64_t sampleRateMilliHz, bool hasSync, plugin::Annotations& out,
             plugin::StreamWriter words);
  Psi5Frames(const Psi5Frames&) = delete;
  Psi5Frames& operator=(const Psi5Frames&) = delete;

  void syncPulse(uint64_t at);
  Psi5Slot takeSlot();
  void take(const Psi5Frame& frame);
  void bitsOnly(const Psi5Frame& frame, uint64_t limit);
  void fail(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value = 0);
  void gapTooShort(uint64_t begin, uint64_t end);
  void cutAtEnd(uint64_t samples);
  uint64_t oldestOpenAt(uint64_t nextFrameBegin);

 private:
  void slotDelay(const Psi5Frame& frame);
  bool readFields(const Psi5Frame& frame);
  void data(const Psi5Frame& frame, uint32_t code);
  void serial(const Psi5Frame& frame, uint32_t messaging);
  void forgetSerial();
  void forgetSerialAfterPause(uint64_t nextFrameBegin);
  void emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text);

  const Psi5Layout layout_;
  const uint64_t rateMilliHz_;
  const uint64_t longestPause_;
  const bool hasSync_;
  plugin::Annotations& out_;
  plugin::StreamWriter words_;

  std::optional<uint64_t> pulse_{};
  size_t slotsSincePulse_ = 0;
  uint64_t lastFrameEnd_ = 0;
  std::vector<SentSerialChannel> channels_;
};

}
