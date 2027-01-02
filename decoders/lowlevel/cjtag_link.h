/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "cjtag_commands.h"
#include "jtag_shifts.h"

namespace bitoscope::decoders_lowlevel {

enum class CjtagMode { unknown, offline, standard, oscan0, oscan1, activation, checkPacket };

class CjtagLink {
 public:
  CjtagLink(plugin::Annotations& out, plugin::StreamWriter shifts, CjtagMode start, bool showBits);

  void rise(uint64_t at, bool tmsc);
  void fall(uint64_t at);
  void dataEdge() { ++edges_; }
  uint64_t oldestOpen() const;
  void finish(uint64_t end);

 private:
  static constexpr uint64_t kNone = UINT64_MAX;

  enum class Part { ntdi, tms, ready, tdo };
  enum class Field { activationCode, extensionCode, registerState };
  enum class Check { preamble, body, postamble };

  bool advanced() const { return mode_ == CjtagMode::oscan0 || mode_ == CjtagMode::oscan1; }
  uint32_t meaningOfBit() const;
  void closeClockBit(uint64_t at);
  void packetBit(uint64_t at, bool bit);
  void tapClock(uint64_t at, bool tms, std::optional<ChainBit> bit);
  void escape(uint32_t edges, uint64_t at);
  void leave(uint64_t at);
  void resetLink(uint64_t at);
  void startActivation();
  void activationBit(uint64_t at);
  void endField(uint64_t at);
  void startCheck();
  void checkBit(uint64_t at);
  void applyFormat(uint64_t at);
  void refuse(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value);

  plugin::Annotations& out_;
  bool showBits_;
  TapReading tap_;
  CjtagRegisters registers_;
  CommandWindow window_;
  CjtagMode mode_;
  CjtagMode clockMode_ = CjtagMode::unknown;

  bool high_ = false;
  bool sampled_ = false;
  uint32_t edges_ = 0;
  uint64_t rise_ = 0;
  uint64_t openBitAt_ = kNone;
  uint32_t openBitClass_ = 0;
  bool openBitValue_ = false;

  Part part_ = Part::ntdi;
  bool tdi_ = false;
  bool tms_ = false;
  uint32_t readyOnes_ = 0;
  uint32_t readyControl_ = 0;
  uint32_t checkDue_ = 0;

  Field field_ = Field::activationCode;
  uint32_t fieldBits_ = 0;
  uint32_t fieldValue_ = 0;
  uint32_t activationCode_ = 0;
  uint64_t fieldBegin_ = 0;
  std::optional<uint32_t> resync_;

  Check check_ = Check::preamble;
  uint64_t checkBegin_ = 0;
  uint32_t bodyBits_ = 0;
  bool lastBodyBit_ = false;
};

}
