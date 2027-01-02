/*
 * SPDX-License-Identifier: MIT
 */

#include "cjtag_commands.h"

#include <algorithm>
#include <array>

#include "native_cjtag.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint32_t kHighestLevel = 7;
constexpr uint32_t kLongestPart = 31;
constexpr uint32_t kStmc = 0;
constexpr uint32_t kStfmt = 3;
constexpr uint32_t kScnb = 8;

constexpr std::array<uint32_t, 9> kCommandClasses{
    NativeCjtag::kClassStmc,  NativeCjtag::kClassStc1, NativeCjtag::kClassStc2,
    NativeCjtag::kClassStfmt, NativeCjtag::kClassMss,  NativeCjtag::kClassReservedCommand,
    NativeCjtag::kClassReservedCommand, NativeCjtag::kClassCce, NativeCjtag::kClassScnb};

enum StateControl : uint32_t { kExitLevel = 1, kSuspend = 2, kInhibitZeroBitScans = 3 };
enum StmcGroup : uint32_t { kState = 0, kReady = 2, kDelay = 3 };

}

CommandWindow::Done CommandWindow::clock(uint64_t at, std::optional<TapState> before, std::optional<TapState> now) {
  if (before == TapState::shiftDr) ++shiftClocks_;
  if (now == before || !now) return Done::nothing;
  switch (*now) {
    case TapState::testLogicReset: inhibited_ = false; [[fallthrough]];
    case TapState::selectIrScan: close(); break;
    case TapState::captureDr:
      scanOpen_ = true;
      scanShifted_ = false;
      captureAt_ = at;
      shiftClocks_ = 0;
      break;
    case TapState::shiftDr:
      if (!scanShifted_) lock(at);
      scanShifted_ = true;
      break;
    case TapState::updateDr:
      if (scanOpen_) return endScan(at);
      break;
    default: break;
  }
  return Done::nothing;
}

void CommandWindow::reset() {
  close();
  inhibited_ = false;
}

uint64_t CommandWindow::oldestOpen() const {
  const bool mayBeShown = scanOpen_ && (takesCommands() || (!locked_ && !scanShifted_));
  return (std::min)(mayBeShown ? captureAt_ : kNone, part_ == 1 ? commandBegin_ : kNone);
}

void CommandWindow::close() {
  level_ = 0;
  locked_ = false;
  lockingScan_ = false;
  scanOpen_ = false;
  part_ = 0;
}

void CommandWindow::lock(uint64_t at) {
  if (locked_ || inhibited_ || level_ == 0) return;
  if (level_ == 1) {
    level_ = 0;
    return;
  }
  locked_ = true;
  lockingScan_ = true;
  out_.emit(at, at + 1, NativeCjtag::kRowCommands, NativeCjtag::kClassLevelLocked, level_);
}

CommandWindow::Done CommandWindow::endScan(uint64_t at) {
  scanOpen_ = false;
  if (lockingScan_) {
    lockingScan_ = false;
  } else if (takesCommands()) {
    return endCommandPart(at);
  } else if (!locked_ && !inhibited_ && !scanShifted_) {
    level_ = (std::min)(level_ + 1, kHighestLevel);
    out_.emit(captureAt_, at, NativeCjtag::kRowCommands, NativeCjtag::kClassZeroBitScan, level_);
  }
  return Done::nothing;
}

CommandWindow::Done CommandWindow::endCommandPart(uint64_t at) {
  if (part_ == 2) {
    part_ = 0;
    return Done::nothing;
  }
  if (shiftClocks_ > kLongestPart) {
    out_.emit(captureAt_, at, NativeCjtag::kRowErrors, NativeCjtag::kClassLongScan, shiftClocks_);
    part_ = 0;
    return Done::nothing;
  }
  if (part_ == 0) {
    opcode_ = shiftClocks_;
    commandBegin_ = captureAt_;
    part_ = 1;
    return Done::nothing;
  }
  part_ = opcode_ == kScnb ? 2 : 0;
  return execute(at, shiftClocks_);
}

CommandWindow::Done CommandWindow::execute(uint64_t at, uint32_t operand) {
  const uint32_t cls = opcode_ < kCommandClasses.size() ? kCommandClasses[opcode_] : NativeCjtag::kClassReservedCommand;
  out_.emit(commandBegin_, at, NativeCjtag::kRowCommands, cls,
            cls == NativeCjtag::kClassReservedCommand ? opcode_ : operand);
  if (opcode_ == kStfmt) {
    registers_.scanFormat = operand;
    return Done::storedFormat;
  }
  if (opcode_ != kStmc) return Done::command;
  const uint32_t group = operand >> 2;
  const uint32_t value = operand & 3;
  if (group == kReady) registers_.readyControl = value;
  if (group == kDelay) registers_.delayControl = value;
  if (group == kState && value >= kExitLevel) {
    close();
    inhibited_ = value == kSuspend || value == kInhibitZeroBitScans;
  }
  return Done::command;
}

}
