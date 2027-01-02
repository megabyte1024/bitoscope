/*
 * SPDX-License-Identifier: MIT
 */

#include "jtag_shifts.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>

#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::ValueFormat;

namespace {

AnnotationRole roleOf(TapState state) {
  switch (state) {
    case TapState::testLogicReset: return AnnotationRole::start;
    case TapState::shiftDr:
    case TapState::shiftIr: return AnnotationRole::data;
    case TapState::runTestIdle: return AnnotationRole::info;
    default: return AnnotationRole::control;
  }
}

std::string bitCount(uint64_t bits) {
  return std::format("{} {}", display_text::withThousands(bits), bits == 1 ? "bit" : "bits");
}

uint64_t numberOf(std::span<const uint8_t> bytes) {
  uint64_t number = 0;
  for (size_t i = 0; i < sizeof(number); ++i) number |= uint64_t{bytes[i]} << (8 * i);
  return number;
}

void appendBytes(std::string& text, std::span<const uint8_t> bytes) {
  for (const uint8_t byte : bytes) std::format_to(std::back_inserter(text), " {:02X}", byte);
}

void addShiftClass(plugin::DecoderDeclaration& d, uint32_t id, std::string_view name, AnnotationRole role,
                   ValueFormat format, uint32_t rowTdi, uint32_t rowTdo) {
  d.classes.push_back({.id = id, .name = std::string(name), .format = format, .role = role, .rows = {rowTdi, rowTdo}});
}

}

void addStateAndShiftClasses(plugin::DecoderDeclaration& d, const TapIds& ids) {
  const TapRows& rows = ids.rows;
  const TapClasses& classes = ids.classes;
  for (uint32_t i = 0; i < kTapStates; ++i) {
    const auto state = static_cast<TapState>(i);
    d.classes.push_back(
        {.id = classes.firstState + i, .name = std::string(nameOf(state)), .role = roleOf(state), .rows = {rows.state}});
  }
  addShiftClass(d, classes.instruction, "Instruction", AnnotationRole::control, ValueFormat::text, rows.tdi, rows.tdo);
  addShiftClass(d, classes.data, "Data", AnnotationRole::data, ValueFormat::text, rows.tdi, rows.tdo);
  addShiftClass(d, classes.instructionHex, "Instruction", AnnotationRole::control, ValueFormat::hex, rows.tdiHex,
                rows.tdoHex);
  addShiftClass(d, classes.dataHex, "Data", AnnotationRole::data, ValueFormat::hex, rows.tdiHex, rows.tdoHex);
  d.classes.push_back({.id = classes.incompleteShift,
                       .name = "Incomplete shift",
                       .format = ValueFormat::text,
                       .role = AnnotationRole::error,
                       .rows = {rows.errors}});
}

void addShiftedBitClass(plugin::DecoderDeclaration& d, const TapIds& ids) {
  addShiftClass(d, ids.classes.bit, "", AnnotationRole::bit, ValueFormat::decimal, ids.rows.tdiBits, ids.rows.tdoBits);
}

plugin::DecoderOutput shiftsOutput() {
  return {.name = "shifts",
          .description = "instruction and data shifts, TDI in low and TDO in high 8 bits of word",
          .type = plugin::StreamType::packets,
          .width = 16,
          .display = "Shifts",
          .carries = "jtag"};
}

void TapReading::clock(uint64_t at, bool tms, std::optional<ChainBit> bit) {
  endBit(at);
  const std::optional<TapState> before = tap_.state();
  tap_.clock(tms);
  const std::optional<TapState> now = tap_.state();
  if (before == TapState::shiftDr || before == TapState::shiftIr) {
    if (bit) {
      takeBit(at, *bit, before == TapState::shiftIr);
    } else {
      cut(at);
    }
  }
  if (now == before) return;
  enterState(at, before);
  if ((now == TapState::updateDr || now == TapState::updateIr) && bits_ > 0) endShift(at);
}

void TapReading::reset(uint64_t at) {
  endBit(at);
  cut(at);
  const std::optional<TapState> before = tap_.state();
  tap_.reset();
  if (before != TapState::testLogicReset) enterState(at, before);
}

void TapReading::cut(uint64_t at) {
  if (bits_ > 0) cutShift(at, at);
}

void TapReading::leave(uint64_t at) {
  endBit(at);
  if (stateSince_ != kNone) showState(*tap_.state(), at);
  stateSince_ = kNone;
}

void TapReading::park(uint64_t at, std::span<const TapState> states) {
  tap_.narrow(states);
  if (tap_.state() != (instruction_ ? TapState::pauseIr : TapState::pauseDr)) cut(at);
}

void TapReading::resume(uint64_t at) {
  if (stateSince_ == kNone && tap_.state()) stateSince_ = at;
}

uint64_t TapReading::oldestOpen() const { return (std::min)(stateSince_, bits_ > 0 ? pieceBegin_ : kNone); }

void TapReading::finish(uint64_t end) {
  endBit(end);
  if (stateSince_ != kNone) showState(*tap_.state(), end);
  if (bits_ > 0) cutShift(end, end - 1);
}

void TapReading::enterState(uint64_t at, std::optional<TapState> left) {
  if (left && stateSince_ != kNone) showState(*left, at);
  stateSince_ = tap_.state() ? at : kNone;
}

void TapReading::showState(TapState state, uint64_t end) {
  if (end == stateSince_) return;
  out_.emit(stateSince_, end, ids_.rows.state, ids_.classes.firstState + static_cast<uint32_t>(state), 0);
}

void TapReading::takeBit(uint64_t at, ChainBit bit, bool instruction) {
  const uint32_t place = static_cast<uint32_t>(bits_ % kShiftPieceBits);
  if (bits_ == 0) {
    instruction_ = instruction;
    shifts_.put(at, at + 1, plugin::kItemBegin, instruction ? 1 : 0);
  } else if (place == 0) {
    showPiece(at, false);
  }
  if (place == 0) {
    pieceBegin_ = at;
    tdi_.fill(0);
    tdo_.fill(0);
  }
  if (place % 8 == 0) wordBegin_ = at;
  tdi_[place / 8] = static_cast<uint8_t>(tdi_[place / 8] | (bit.tdi ? 1u : 0u) << place % 8);
  tdo_[place / 8] = static_cast<uint8_t>(tdo_[place / 8] | (bit.tdo ? 1u : 0u) << place % 8);
  ++bits_;
  if (place % 8 == 7) putWord(at + 1);
  if (showBits_) {
    openBitAt_ = at;
    openBit_ = bit;
  }
}

void TapReading::endBit(uint64_t at) {
  if (openBitAt_ == kNone) return;
  out_.emit(openBitAt_, at, ids_.rows.tdiBits, ids_.classes.bit, openBit_.tdi ? 1 : 0);
  out_.emit(openBitAt_, at, ids_.rows.tdoBits, ids_.classes.bit, openBit_.tdo ? 1 : 0);
  openBitAt_ = kNone;
}

void TapReading::putWord(uint64_t end) const {
  const size_t byte = (bits_ - 1) % kShiftPieceBits / 8;
  shifts_.put(wordBegin_, end, plugin::kItemData, tdi_[byte] | uint64_t{tdo_[byte]} << 8);
}

void TapReading::endShift(uint64_t at) {
  showPiece(at, true);
  const uint64_t bitsOfCutWord = bits_ % 8;
  if (bitsOfCutWord != 0) putWord(at);
  shifts_.put(at, at + 1, plugin::kItemBoundary, bitsOfCutWord != 0 ? bitsOfCutWord : 8);
  bits_ = 0;
}

void TapReading::cutShift(uint64_t at, uint64_t boundary) {
  emitText(pieceBegin_, at, ids_.rows.errors, ids_.classes.incompleteShift, bitCount(bits_));
  shifts_.put(boundary, boundary + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
  bits_ = 0;
}

void TapReading::showPiece(uint64_t end, bool last) {
  showLine(tdi_, end, last, ids_.rows.tdi, ids_.rows.tdiHex);
  showLine(tdo_, end, last, ids_.rows.tdo, ids_.rows.tdoHex);
}

void TapReading::showLine(const PieceBytes& bytes, uint64_t end, bool last, uint32_t row, uint32_t hexRow) {
  if (bits_ <= kShiftNumberBits) {
    const uint64_t number = numberOf(bytes);
    const uint32_t cls = instruction_ ? ids_.classes.instructionHex : ids_.classes.dataHex;
    out_.emit(pieceBegin_, end, hexRow, cls, number);
    showText(end, row, std::format("{} 0x{:0{}X}", bitCount(bits_), number, (bits_ + 3) / 4));
    return;
  }
  const uint64_t first = (bits_ - 1) / kShiftPieceBits * kShiftPieceBits;
  const bool whole = last && first == 0;
  std::string text = whole ? bitCount(bits_) : rangeText(first, last);
  appendBytes(text, std::span(bytes).first((bits_ - first + 7) / 8));
  showText(end, row, text);
}

std::string TapReading::rangeText(uint64_t first, bool last) const {
  const std::string from = display_text::withThousands(first);
  const std::string to = display_text::withThousands(bits_ - 1);
  const std::string range = first == bits_ - 1 ? std::format("bit {}", from) : std::format("bits {} to {}", from, to);
  return last ? std::format("{} of {}:", range, display_text::withThousands(bits_)) : std::format("{}:", range);
}

void TapReading::showText(uint64_t end, uint32_t row, std::string_view text) {
  emitText(pieceBegin_, end, row, instruction_ ? ids_.classes.instruction : ids_.classes.data, text);
}

void TapReading::emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text) {
  out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

}
