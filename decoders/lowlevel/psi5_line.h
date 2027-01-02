/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "psi5_frame.h"

namespace bitoscope::decoders_lowlevel {

struct Psi5Timing {
  explicit Psi5Timing(const plugin::DecodeJob& job);
  bool isBitTime(uint64_t samples) const;
  uint64_t lateSamples() const;

  struct Window {
    uint64_t least = 0;
    uint64_t most = 0;
  };

  Window slowRate{};
  Window fastRate{};
  uint64_t longestBit = 0;
  uint64_t quiet = 0;
};

class Psi5Line {
 public:
  Psi5Line(const Psi5Timing& timing, Psi5Frames& frames) : timing_(timing), frames_(frames) {}
  Psi5Line(const Psi5Line&) = delete;
  Psi5Line& operator=(const Psi5Line&) = delete;

  void edge(uint64_t at, bool level);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t samples);

 private:
  enum class State : uint8_t { waitsForRest, waitsForEdge, startBits, reading };

  void advance(uint64_t position);
  void beginFrame(uint64_t at, bool level);
  void startEdge(uint64_t at);
  void wrongStartBits(uint64_t last);
  void bitEdge(uint64_t at, bool level);
  void addBit(uint64_t at, bool level);
  void endFrame();
  bool isGapShort(uint64_t nextEdge) const;
  void wrongCode(uint64_t end);
  uint64_t span() const { return frame_.middles.back() - first_; }
  uint64_t intervals() const { return frame_.bits.size() - 1; }
  uint64_t wholeBitAtMost() const;

  const Psi5Timing timing_;
  Psi5Frames& frames_;

  State state_ = State::waitsForRest;
  uint64_t last_ = 0;
  bool level_ = false;
  bool idle_ = false;
  uint64_t first_ = 0;
  uint64_t second_ = 0;
  uint32_t startEdges_ = 0;
  bool lastWasMiddle_ = false;
  uint64_t previousEnd_ = 0;
  std::optional<uint64_t> shortGapFrom_{};
  Psi5Frame frame_{};
};

}
