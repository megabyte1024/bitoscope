/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <bitset>
#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "i3c_operations.h"

namespace bitoscope::decoders_lowlevel {

struct I3cClock {
  uint64_t rise = 0;
  bool level = false;
};

enum class I3cPattern { hdrRestart, hdrExit, targetReset };

class I3cBus {
 public:
  I3cBus(plugin::Annotations& out, uint64_t shortHigh, bool showBits)
      : out_(out), operations_(out), shortHigh_(shortHigh), showBits_(showBits) {}

  void rise(uint64_t at);
  void bit(uint64_t rise, uint64_t fall, bool level);
  void condition(uint64_t at, bool start, std::optional<I3cClock> clock);
  void pattern(I3cPattern found, uint64_t begin, uint64_t at);
  void rest(uint64_t at);
  void finish(uint64_t end);

  bool inHdr() const { return hdr_; }
  bool insideWord() const { return bits_ > 0; }
  bool takesBits() const { return inTransfer_ && !hdr_ && !awaitsCondition_; }
  uint64_t oldestOpen() const;

 private:
  enum class Phase { header, data, provisionedId, assignedAddress };
  enum class Segment { none, privateData, commandCode, broadcast, directDefining, directTarget };
  struct Command {
    uint8_t code = 0;
    std::optional<uint8_t> defining{};
    uint32_t bytes = 0;
  };
  struct Pending {
    bool interrupt = false;
    uint64_t begin = 0;
    uint8_t address = 0;
    bool ack = false;
  };

  void takeBit(uint64_t rise, uint64_t end, bool level);
  void wordDone(uint64_t end);
  void idBit(uint64_t rise, uint64_t end);
  void addressBit(uint64_t rise, uint64_t end, bool level);
  void showByte(uint64_t end);
  void ninth(uint64_t rise, uint64_t end, bool level);
  void addressAnswered(uint64_t rise, uint64_t end, bool ack);
  void dataDone(uint64_t rise, uint64_t end, bool level);
  void assigned(uint64_t rise, uint64_t end, bool ack);
  void startSegment(uint64_t rise, uint64_t end, bool ack);
  void startAssignment(uint64_t end, bool ack);
  void startTarget(uint64_t rise, uint64_t end, bool ack);
  void startPrivate(uint64_t end, bool ack);
  void takeByte(uint64_t end);
  void takeCommand(uint64_t end);
  void takeCommandByte(uint64_t end);
  void takeAddress();
  bool definingByteNext() const;
  bool addressByteNext() const;
  void enterHdr(uint64_t end);
  void endHdrPiece(uint64_t end);
  void answerPending(uint64_t end, bool atCondition);
  void provePending(uint64_t end);
  bool readingData() const { return phase_ == Phase::data && read_; }
  bool provenI3c() const;

  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value = 0) {
    out_.emit(begin, end, row, cls, value);
  }

  plugin::Annotations& out_;
  I3cOperations operations_;
  uint64_t shortHigh_;
  bool showBits_;

  std::bitset<128> assigned_;
  bool inTransfer_ = false;
  bool awaitsCondition_ = false;
  bool afterStart_ = false;

  Phase phase_ = Phase::header;
  Segment segment_ = Segment::none;
  uint32_t bits_ = 0;
  uint64_t value_ = 0;
  uint64_t wordBegin_ = 0;
  bool fast_ = false;
  uint8_t byte_ = 0;

  uint8_t address_ = 0;
  bool read_ = false;
  uint64_t headerBegin_ = 0;
  std::optional<Command> command_;
  std::optional<Pending> pending_;
  bool assignmentArmed_ = false;
  uint64_t provisionedId_ = 0;
  uint8_t bcr_ = 0;
  uint8_t dcr_ = 0;
  uint64_t partBegin_ = 0;
  std::optional<uint8_t> nackedRead_;

  bool hdr_ = false;
  uint32_t hdrMode_ = 0;
  uint32_t hdrClocks_ = 0;
  std::optional<uint64_t> hdrPiece_;
};

}
