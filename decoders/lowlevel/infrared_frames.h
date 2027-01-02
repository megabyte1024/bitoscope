/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "bitoscope_decoder_cpp.h"
#include "infrared_timing.h"

namespace bitoscope::decoders_lowlevel {

class InfraredFrames {
 public:
  InfraredFrames(const InfraredTiming& timing, plugin::Annotations& out, bool showBits)
      : timing_(timing), out_(out), showBits_(showBits) {}
  InfraredFrames(const InfraredFrames&) = delete;
  InfraredFrames& operator=(const InfraredFrames&) = delete;

  void beginMark(uint64_t at);
  void endMark(uint64_t at);
  void skipCutMark(uint64_t end) { quietSince_ = end; }
  void advance(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  enum class Phase : uint8_t { idle, leaderSpace, frame };
  enum class Protocol : uint8_t { nec, necRepeat, samsung, sirc, rc5, rc6 };
  struct Pulse {
    uint64_t begin = 0;
    uint64_t end = 0;
    uint64_t length() const { return end - begin; }
  };
  struct Bit {
    Pulse at;
    bool value = false;
  };
  static constexpr size_t kMostBits = 32;

  bool isBiPhase() const { return protocol_ == Protocol::rc5 || protocol_ == Protocol::rc6; }
  bool isProven() const;
  bool mayBeginRc5() const;
  size_t bitsOfFrame() const;
  size_t unitsOfHalfBit() const;
  uint64_t longestQuiet() const;

  void judgeLoneMark();
  void judgeLeader(uint64_t nextMark);
  void beginFrame(Protocol protocol, uint64_t begin);
  void endFrame();
  void breakOff();
  void fail(uint32_t errorClass, const Pulse& at);

  void takeMark();
  void takeSpace(const Pulse& space);
  void takeDistance(const Pulse& wholeBit);
  void takeSircSpace(const Pulse& space);
  void takeUnits(bool isMark, const Pulse& pulse);
  void takeUnit(bool isMark, const Pulse& unit, const Pulse& pulse);
  void fillLastHalfBit();
  void addBit(const Pulse& at, bool value);

  void showBit(const Bit& bit);
  void showFieldsSoFar();
  void showFieldsOfSircEnd();
  void showField(uint32_t cls, size_t firstBit, size_t bits, uint64_t value);
  void showKey();
  void emitError(uint32_t cls, const Pulse& at, uint64_t value = 0);

  uint32_t lsbFirst(size_t firstBit, size_t bits) const;
  uint32_t msbFirst(size_t firstBit, size_t bits) const;
  bool hasShortAddress() const;
  uint32_t addressOfTwoBytes() const;
  bool invertedCommandFits() const;
  uint32_t rc5Command() const;
  std::string keyText() const;

  const InfraredTiming timing_;
  plugin::Annotations& out_;
  const bool showBits_;

  Phase phase_ = Phase::idle;
  Protocol protocol_ = Protocol::nec;
  bool inMark_ = false;
  Pulse mark_;
  uint64_t lastMarkEnd_ = 0;
  uint64_t spaceBeforeMark_ = 0;
  uint64_t quietSince_ = 0;

  uint64_t frameBegin_ = 0;
  std::array<Bit, kMostBits> bits_{};
  size_t count_ = 0;

  size_t unitsIntoBit_ = 0;
  bool firstHalfIsMark_ = false;
  uint64_t bitBegin_ = 0;
};

}
