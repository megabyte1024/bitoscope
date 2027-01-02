/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct OneWireSpeed {
  uint64_t oneIsBelow = 0;
  uint64_t longestZero = 0;
  uint64_t shortestSlot = 0;
  uint64_t shortestReset = 0;
  uint64_t longestReset = 0;
  uint64_t presenceWindow = 0;
  uint64_t longestPresence = 0;
};

struct OneWireTiming {
  static constexpr uint64_t kLowestRateMilliHz = 200'000'000;
  static constexpr uint64_t kLowestOverdriveRateMilliHz = 2'000'000'000;

  explicit OneWireTiming(uint64_t sampleRateMilliHz);

  OneWireSpeed standard;
  OneWireSpeed overdrive;
  uint64_t overdriveProof = 0;
  uint64_t closerThanStandardSlots = 0;
  bool overdriveReadable = false;
};

class OneWireBus {
 public:
  OneWireBus(const OneWireTiming& timing, plugin::Annotations& out, plugin::StreamWriter transfers)
      : timing_(timing), out_(out), transfers_(transfers) {}
  OneWireBus(const OneWireBus&) = delete;
  OneWireBus& operator=(const OneWireBus&) = delete;

  void start(bool level);
  void change(uint64_t at, bool level);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t end);

 private:
  struct Low {
    uint64_t fall = 0;
    uint64_t rise = 0;
    uint64_t length() const { return rise - fall; }
  };
  struct Slot {
    uint64_t begin = 0;
    uint64_t end = 0;
    bool bit = false;
  };
  enum class Phase : uint8_t { unknownSpeed, tooFast, awaitPresence, slots };
  enum class Part : uint8_t { command, romCode, search, data, unknownCommand };
  enum class SearchStep : uint8_t { bit, complement, choice };
  enum class Cut : uint8_t { byReset, byWrongLow, byCaptureEnd };

  static constexpr uint32_t kSlotsOfProof = 8;

  void advance(uint64_t position);
  void rise(const Low& low);
  void take(const Low& low);
  void collect(const Low& low);
  void replayCollected();
  void beginReset(const Low& low, const OneWireSpeed& speed);
  void beginPacket(uint64_t presence, uint64_t end);
  void endPacket(uint64_t at, Cut cut);
  void wrongLow(const Low& low);
  void closeSlot(uint64_t end);
  void takeBit(const Slot& slot);
  void takeByteBit(const Slot& slot);
  void takeSearchBit(const Slot& slot);
  void addToRomCode(const Slot& slot);
  void romCommand(uint32_t command, uint64_t end);
  void finishRomCode(uint64_t end);
  bool romCodeIsOpen() const;
  void emitError(uint64_t begin, uint64_t end, uint32_t cls);

  const OneWireTiming timing_;
  plugin::Annotations& out_;
  plugin::StreamWriter transfers_;

  Phase phase_ = Phase::unknownSpeed;
  const OneWireSpeed* speed_ = &timing_.standard;

  bool low_ = false;
  bool fallSeen_ = false;
  uint64_t fellAt_ = 0;
  std::optional<Slot> openSlot_;

  std::array<Low, kSlotsOfProof + 2> collected_{};
  size_t numCollected_ = 0;
  uint32_t fastSlots_ = 0;

  Low reset_;
  bool resetFallSeen_ = false;
  bool packetOpen_ = false;

  Part part_ = Part::command;
  uint32_t byteBits_ = 0;
  uint32_t byte_ = 0;
  uint64_t byteBegin_ = 0;

  uint32_t codeBits_ = 0;
  uint64_t code_ = 0;
  uint64_t codeBegin_ = 0;
  uint64_t crcBegin_ = 0;

  SearchStep searchStep_ = SearchStep::bit;
  uint64_t searchStepsBegin_ = 0;
  bool bitWasOne_ = false;
  bool nobodyAnswered_ = false;
};

}
