/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct SdTransfer {
  bool write = false;
  uint32_t width = 1;
  bool widthFromStartBits = false;
  uint32_t bytes = 512;
  uint32_t blocks = 0;
  bool openEnded = false;
};

class SdDataLines {
 public:
  SdDataLines(plugin::Annotations& out, plugin::StreamWriter blocks) : out_(out), blocks_(blocks) {}

  void arm(const SdTransfer& transfer, uint64_t at, uint64_t before);
  void stop(uint64_t at, uint64_t before, bool asked);
  void clock(uint64_t at, uint64_t before, uint32_t levels);
  void finish(uint64_t lastClock, uint64_t samples);
  uint64_t oldestOpen() const;

 private:
  enum class State { off, waitIdle, waitStart, data, crc, end, waitStatus, status };

  bool blockOpen() const { return state_ == State::data || state_ == State::crc || state_ == State::end; }
  void error(uint64_t before, uint64_t at, uint32_t cls, uint64_t value = 0);
  void startBlock(uint64_t at, uint32_t levels);
  void takeData(uint64_t at, uint32_t levels);
  void takeCrc(uint32_t levels);
  void endBlock(uint64_t at, uint64_t before, uint32_t levels);
  void awaitStatusStart(uint64_t at, uint64_t before, uint32_t levels);
  void takeStatus(uint64_t at, uint64_t before, uint32_t levels);
  void afterBlock();
  uint32_t lineMask() const { return (1u << transfer_.width) - 1; }

  plugin::Annotations& out_;
  plugin::StreamWriter blocks_;
  State state_ = State::off;
  SdTransfer transfer_;
  uint32_t blocksLeft_ = 0;
  uint64_t start_ = 0;
  uint64_t byteStart_ = 0;
  uint32_t count_ = 0;
  uint32_t byte_ = 0;
  uint32_t bitsOfByte_ = 0;
  uint32_t status_ = 0;
  std::vector<uint8_t> bytes_;
  std::array<uint16_t, 4> computed_{};
  std::array<uint16_t, 4> received_{};
};

}
