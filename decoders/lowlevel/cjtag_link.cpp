/*
 * SPDX-License-Identifier: MIT
 */

#include "cjtag_link.h"

#include <algorithm>
#include <array>
#include <span>

#include "native_cjtag.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeCjtag;

constexpr uint32_t kFewestCustomEdges = 2;
constexpr uint32_t kFewestDeselectionEdges = 4;
constexpr uint32_t kFewestSelectionEdges = 6;
constexpr uint32_t kFewestResetEdges = 8;

constexpr uint32_t escapeClass(uint32_t edges) {
  if (edges >= kFewestResetEdges) return N::kClassResetEscape;
  if (edges >= kFewestSelectionEdges) return N::kClassSelectionEscape;
  return edges >= kFewestDeselectionEdges ? N::kClassDeselectionEscape : N::kClassCustomEscape;
}

constexpr uint32_t kTechnologyBits = 3;
constexpr uint32_t kResyncBits = 3;
constexpr uint32_t kShortForm = 8;
constexpr std::array<uint32_t, 4> kFormatOfTopology{2, 2, 3, 9};
constexpr uint32_t kReadyShift = 15;
constexpr uint32_t kDelayShift = 17;
constexpr uint32_t kFormatShift = 19;

constexpr uint32_t kFirstAdvancedFormat = 8;
constexpr uint32_t kOscan0 = 8;
constexpr uint32_t kOscan1 = 9;
constexpr uint32_t kJscanFormats = 4;
constexpr uint32_t kOscanFormats = 8;

constexpr uint32_t formatClass(uint32_t format) {
  if (format < kJscanFormats) return N::kClassJscan0 + format;
  if (format >= kOscan0 && format < kOscan0 + kOscanFormats) return N::kClassOscan0 + format - kOscan0;
  return N::kClassReservedFormat;
}

struct FieldShape {
  uint32_t bits;
  uint32_t bitClass;
  uint32_t cls;
};

constexpr std::array<FieldShape, 3> kFields{{{4, N::kClassBitOac, N::kClassActivationCode},
                                             {4, N::kClassBitEc, N::kClassExtensionCode},
                                             {24, N::kClassBitRegister, N::kClassRegisterState}}};

constexpr std::array<TapState, 2> kIdleOrReset{TapState::runTestIdle, TapState::testLogicReset};
constexpr std::array<TapState, 1> kSelectDr{TapState::selectDrScan};
constexpr std::array<TapState, 1> kPauseIr{TapState::pauseIr};
constexpr std::array<TapState, 1> kPauseDr{TapState::pauseDr};
constexpr std::array<std::span<const TapState>, 4> kResyncStates{kIdleOrReset, kSelectDr, kPauseIr, kPauseDr};

}

CjtagLink::CjtagLink(plugin::Annotations& out, plugin::StreamWriter shifts, CjtagMode start, bool showBits)
    : out_(out), showBits_(showBits), tap_(out, shifts, N::kTapIds, showBits), window_(out, registers_), mode_(start) {}

void CjtagLink::rise(uint64_t at, bool tmsc) {
  closeClockBit(at);
  high_ = true;
  edges_ = 0;
  rise_ = at;
  sampled_ = tmsc;
  clockMode_ = mode_;
  if (showBits_) {
    openBitAt_ = at;
    openBitClass_ = meaningOfBit();
    openBitValue_ = tmsc;
  }
  if (mode_ == CjtagMode::standard) tapClock(at, tmsc, std::nullopt);
  else if (advanced()) packetBit(at, tmsc);
}

void CjtagLink::fall(uint64_t at) {
  if (!high_) return;
  high_ = false;
  if (clockMode_ == CjtagMode::activation) activationBit(at);
  else if (clockMode_ == CjtagMode::checkPacket) checkBit(at);
  if (edges_ >= kFewestCustomEdges) escape(edges_, at);
}

uint64_t CjtagLink::oldestOpen() const {
  const bool inField = mode_ == CjtagMode::activation && fieldBits_ > 0;
  const bool inCheck = mode_ == CjtagMode::checkPacket && check_ == Check::body;
  return (std::min)({tap_.oldestOpen(), window_.oldestOpen(), openBitAt_, high_ ? rise_ : kNone,
                     inField ? fieldBegin_ : kNone, inCheck ? checkBegin_ : kNone});
}

void CjtagLink::finish(uint64_t end) {
  closeClockBit(end);
  tap_.finish(end);
}

uint32_t CjtagLink::meaningOfBit() const {
  switch (mode_) {
    case CjtagMode::standard: return N::kClassBitTms;
    case CjtagMode::activation: return kFields[static_cast<size_t>(field_)].bitClass;
    case CjtagMode::checkPacket: return N::kClassBitCp;
    case CjtagMode::oscan0:
    case CjtagMode::oscan1: break;
    default: return N::kClassBitTmsc;
  }
  switch (part_) {
    case Part::ntdi: return N::kClassBitNtdi;
    case Part::tms: return N::kClassBitTms;
    case Part::ready: return N::kClassBitRdy;
    default: return N::kClassBitTdo;
  }
}

void CjtagLink::closeClockBit(uint64_t at) {
  if (openBitAt_ == kNone) return;
  out_.emit(openBitAt_, at, N::kRowBits, openBitClass_, openBitValue_ ? 1 : 0);
  openBitAt_ = kNone;
}

void CjtagLink::packetBit(uint64_t at, bool bit) {
  switch (part_) {
    case Part::ntdi:
      tdi_ = !bit;
      part_ = Part::tms;
      break;
    case Part::tms:
      tms_ = bit;
      readyOnes_ = 0;
      part_ = mode_ == CjtagMode::oscan0 ? Part::ready : Part::tdo;
      break;
    case Part::ready:
      if (bit && ++readyOnes_ > readyControl_) part_ = Part::tdo;
      break;
    case Part::tdo:
      part_ = Part::ntdi;
      tapClock(at, tms_, ChainBit{tdi_, bit});
      break;
  }
}

void CjtagLink::tapClock(uint64_t at, bool tms, std::optional<ChainBit> bit) {
  const std::optional<TapState> before = tap_.state();
  tap_.clock(at, tms, bit);
  const CommandWindow::Done done = window_.clock(at, before, tap_.state());
  if (checkDue_ > 0 && --checkDue_ == 0) startCheck();
  if (done == CommandWindow::Done::nothing) return;
  const bool switchesToAdvanced =
      done == CommandWindow::Done::storedFormat && registers_.scanFormat >= kFirstAdvancedFormat;
  if (advanced()) checkDue_ = 2;
  else if (switchesToAdvanced) checkDue_ = 1;
}

void CjtagLink::escape(uint32_t edges, uint64_t at) {
  out_.emit(rise_, at, N::kRowEscapes, escapeClass(edges), edges);
  if (edges < kFewestDeselectionEdges) return;
  if (edges >= kFewestResetEdges) return resetLink(at);
  leave(at);
  if (edges >= kFewestSelectionEdges) startActivation();
}

void CjtagLink::leave(uint64_t at) {
  tap_.leave(at);
  window_.reset();
  checkDue_ = 0;
  resync_.reset();
  mode_ = CjtagMode::offline;
}

void CjtagLink::resetLink(uint64_t at) {
  tap_.reset(at);
  window_.reset();
  checkDue_ = 0;
  resync_.reset();
  registers_ = {};
  readyControl_ = 0;
  mode_ = CjtagMode::standard;
  tap_.resume(at);
}

void CjtagLink::startActivation() {
  mode_ = CjtagMode::activation;
  field_ = Field::activationCode;
  fieldBits_ = 0;
  fieldValue_ = 0;
}

void CjtagLink::activationBit(uint64_t at) {
  if (fieldBits_ == 0) fieldBegin_ = rise_;
  fieldValue_ |= (sampled_ ? 1u : 0u) << fieldBits_;
  if (++fieldBits_ == kFields[static_cast<size_t>(field_)].bits) endField(at);
}

void CjtagLink::endField(uint64_t at) {
  const uint32_t value = fieldValue_;
  out_.emit(fieldBegin_, at, N::kRowControl, kFields[static_cast<size_t>(field_)].cls, value);
  fieldBits_ = 0;
  fieldValue_ = 0;
  switch (field_) {
    case Field::activationCode:
      activationCode_ = value;
      field_ = Field::extensionCode;
      if ((value & kTechnologyBits) != 0) refuse(fieldBegin_, at, N::kClassUnknownCode, value);
      break;
    case Field::extensionCode:
      resync_ = value & kResyncBits;
      if ((value & kShortForm) == 0) {
        field_ = Field::registerState;
        break;
      }
      registers_.scanFormat = kFormatOfTopology[activationCode_ >> 2];
      startCheck();
      break;
    case Field::registerState:
      registers_.readyControl = (value >> kReadyShift) & 3;
      registers_.delayControl = (value >> kDelayShift) & 3;
      registers_.scanFormat = value >> kFormatShift;
      startCheck();
      break;
  }
}

void CjtagLink::startCheck() {
  mode_ = CjtagMode::checkPacket;
  check_ = Check::preamble;
  bodyBits_ = 0;
}

void CjtagLink::checkBit(uint64_t at) {
  switch (check_) {
    case Check::preamble:
      checkBegin_ = rise_;
      check_ = Check::body;
      break;
    case Check::body:
      if (++bodyBits_ > 1 && sampled_ == lastBodyBit_) {
        out_.emit(checkBegin_, at, N::kRowControl, sampled_ ? N::kClassCheckReset : N::kClassCheckPacket, bodyBits_);
        check_ = Check::postamble;
      }
      lastBodyBit_ = sampled_;
      break;
    case Check::postamble:
      if (lastBodyBit_) resetLink(at);
      else applyFormat(at);
      break;
  }
}

void CjtagLink::applyFormat(uint64_t at) {
  const uint32_t format = registers_.scanFormat;
  out_.emit(rise_, at, N::kRowControl, formatClass(format), format);
  const bool standard = format < kJscanFormats;
  if (!standard && format != kOscan0 && format != kOscan1) {
    return refuse(rise_, at, N::kClassUnsupportedFormat, format);
  }
  if (!standard && registers_.delayControl != 0) {
    return refuse(rise_, at, N::kClassUnsupportedDelay, registers_.delayControl);
  }
  mode_ = standard ? CjtagMode::standard : format == kOscan0 ? CjtagMode::oscan0 : CjtagMode::oscan1;
  part_ = Part::ntdi;
  readyControl_ = registers_.readyControl;
  if (resync_) tap_.park(at, kResyncStates[*resync_]);
  resync_.reset();
  tap_.resume(at);
}

void CjtagLink::refuse(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value) {
  leave(end);
  tap_.cut(end);
  out_.emit(begin, end, N::kRowErrors, cls, value);
}

}
