/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

#include "bitoscope_decoder_cpp.h"
#include "jtag_tap.h"

namespace bitoscope::decoders_lowlevel {

struct CjtagRegisters {
  uint32_t scanFormat = 0;
  uint32_t readyControl = 0;
  uint32_t delayControl = 0;
};

class CommandWindow {
 public:
  enum class Done { nothing, command, storedFormat };

  CommandWindow(plugin::Annotations& out, CjtagRegisters& registers) : out_(out), registers_(registers) {}

  Done clock(uint64_t at, std::optional<TapState> before, std::optional<TapState> now);
  void reset();
  uint64_t oldestOpen() const;

 private:
  static constexpr uint64_t kNone = UINT64_MAX;

  bool takesCommands() const { return locked_ && level_ == 2; }
  void close();
  void lock(uint64_t at);
  Done endScan(uint64_t at);
  Done endCommandPart(uint64_t at);
  Done execute(uint64_t at, uint32_t operand);

  plugin::Annotations& out_;
  CjtagRegisters& registers_;

  uint32_t level_ = 0;
  bool locked_ = false;
  bool inhibited_ = false;

  bool scanOpen_ = false;
  bool scanShifted_ = false;
  bool lockingScan_ = false;
  uint64_t captureAt_ = 0;
  uint32_t shiftClocks_ = 0;

  uint32_t part_ = 0;
  uint32_t opcode_ = 0;
  uint64_t commandBegin_ = 0;
};

}
