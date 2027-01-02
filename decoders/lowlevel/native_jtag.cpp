/*
 * SPDX-License-Identifier: MIT
 */

#include "native_jtag.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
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

}

DecoderDeclaration NativeJtag::declaration() const {
  DecoderDeclaration d;
  d.name = "jtag";
  d.display = "JTAG";
  d.version = "0.6.0";
  d.channels = {{.name = "tck", .description = "test clock", .display = "TCK"},
                {.name = "tms", .description = "test mode select", .display = "TMS"},
                {.name = "tdi", .description = "data into chain", .display = "TDI"},
                {.name = "tdo", .description = "data out of chain", .display = "TDO"},
                {.name = "trst", .description = "reset of TAP, active low", .optional = true, .display = "TRST"},
                {.name = "srst", .description = "reset of system, active low", .optional = true, .display = "SRST"}};
  d.options = {{.name = "show_bits",
                .description = "one annotation per shifted bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  for (uint32_t i = 0; i < kTapStates; ++i) {
    const auto state = static_cast<TapState>(i);
    d.classes.push_back({.id = kClassFirstState + i,
                         .name = std::string(nameOf(state)),
                         .role = roleOf(state),
                         .rows = {kRowState}});
  }
  const auto addShift = [&d](uint32_t id, std::string_view name, AnnotationRole role, ValueFormat format, uint32_t rowTdi,
                             uint32_t rowTdo) {
    d.classes.push_back({.id = id, .name = std::string(name), .format = format, .role = role, .rows = {rowTdi, rowTdo}});
  };
  addShift(kClassInstruction, "Instruction", AnnotationRole::control, ValueFormat::text, kRowTdi, kRowTdo);
  addShift(kClassData, "Data", AnnotationRole::data, ValueFormat::text, kRowTdi, kRowTdo);
  addShift(kClassInstructionHex, "Instruction", AnnotationRole::control, ValueFormat::hex, kRowTdiHex, kRowTdoHex);
  addShift(kClassDataHex, "Data", AnnotationRole::data, ValueFormat::hex, kRowTdiHex, kRowTdoHex);
  d.classes.push_back({.id = kClassIncompleteShift,
                       .name = "Incomplete shift",
                       .format = ValueFormat::text,
                       .role = AnnotationRole::error,
                       .rows = {kRowErrors}});
  d.classes.push_back({.id = kClassResetActive,
                       .name = "Reset line active",
                       .role = AnnotationRole::start,
                       .rows = {kRowTrst, kRowSrst}});
  addShift(kClassBit, "", AnnotationRole::bit, ValueFormat::decimal, kRowTdiBits, kRowTdoBits);
  d.rows = {{kRowState, "State"},       {kRowTdiBits, "TDI bits"}, {kRowTdiHex, "TDI hex"}, {kRowTdi, "TDI"},
            {kRowTdoBits, "TDO bits"}, {kRowTdoHex, "TDO hex"},   {kRowTdo, "TDO"},        {kRowTrst, "TRST", "trst"},
            {kRowSrst, "SRST", "srst"}, {kRowErrors, "Errors"}};
  d.outputs = {{.name = "shifts",
                .description = "instruction and data shifts, TDI in low and TDO in high 8 bits of word",
                .type = plugin::StreamType::packets,
                .width = 16,
                .display = "Shifts",
                .carries = "jtag"}};
  return d;
}

namespace {

constexpr uint64_t kNone = UINT64_MAX;

struct ChainBit {
  bool tdi = false;
  bool tdo = false;
};

using PieceBytes = std::array<uint8_t, NativeJtag::kPieceBits / 8>;

std::string bitCount(uint64_t bits) {
  return std::format("{} {}", display_text::withThousands(bits), bits == 1 ? "bit" : "bits");
}

uint64_t numberOf(const PieceBytes& bytes) {
  uint64_t number = 0;
  for (size_t i = 0; i < sizeof(number); ++i) number |= uint64_t{bytes[i]} << (8 * i);
  return number;
}

void appendBytes(std::string& text, std::span<const uint8_t> bytes) {
  for (const uint8_t byte : bytes) std::format_to(std::back_inserter(text), " {:02X}", byte);
}

class JtagJob {
 public:
  JtagJob(plugin::Annotations& out, plugin::StreamWriter shifts, bool showBits)
      : out_(out), shifts_(shifts), showBits_(showBits) {}

  void setTrst(uint64_t at, bool low) {
    if (low && trstLowSince_ == kNone) resetTap(at);
    setResetLine(at, low, trstLowSince_, NativeJtag::kRowTrst);
  }

  void setSrst(uint64_t at, bool low) { setResetLine(at, low, srstLowSince_, NativeJtag::kRowSrst); }

  void clock(uint64_t at, bool tms, ChainBit bit) {
    if (trstLowSince_ != kNone) return;
    endBit(at);
    const std::optional<TapState> before = tap_.state();
    tap_.clock(tms);
    const std::optional<TapState> now = tap_.state();
    if (before == TapState::shiftDr || before == TapState::shiftIr) takeBit(at, bit, before == TapState::shiftIr);
    if (now == before) return;
    enterState(at, before);
    if ((now == TapState::updateDr || now == TapState::updateIr) && bits_ > 0) endShift(at);
  }

  uint64_t oldestOpen() const {
    return (std::min)({stateSince_, bits_ > 0 ? pieceBegin_ : kNone, srstLowSince_});
  }

  void finish(uint64_t end) {
    endBit(end);
    if (const auto state = tap_.state()) showState(*state, end);
    if (bits_ > 0) cutShift(end, end - 1);
    setResetLine(end, false, trstLowSince_, NativeJtag::kRowTrst);
    setResetLine(end, false, srstLowSince_, NativeJtag::kRowSrst);
  }

 private:
  void setResetLine(uint64_t at, bool low, uint64_t& lowSince, uint32_t row) {
    if (low == (lowSince != kNone)) return;
    if (!low) out_.emit(lowSince, at, row, NativeJtag::kClassResetActive, 0);
    lowSince = low ? at : kNone;
  }

  void resetTap(uint64_t at) {
    endBit(at);
    if (bits_ > 0) cutShift(at, at);
    const std::optional<TapState> before = tap_.state();
    tap_.reset();
    if (before != TapState::testLogicReset) enterState(at, before);
  }

  void enterState(uint64_t at, std::optional<TapState> left) {
    if (left) showState(*left, at);
    stateSince_ = tap_.state() ? at : kNone;
  }

  void showState(TapState state, uint64_t end) {
    out_.emit(stateSince_, end, NativeJtag::kRowState, NativeJtag::kClassFirstState + static_cast<uint32_t>(state), 0);
  }

  void takeBit(uint64_t at, ChainBit bit, bool instruction) {
    const uint32_t place = static_cast<uint32_t>(bits_ % NativeJtag::kPieceBits);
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

  void endBit(uint64_t at) {
    if (openBitAt_ == kNone) return;
    out_.emit(openBitAt_, at, NativeJtag::kRowTdiBits, NativeJtag::kClassBit, openBit_.tdi ? 1 : 0);
    out_.emit(openBitAt_, at, NativeJtag::kRowTdoBits, NativeJtag::kClassBit, openBit_.tdo ? 1 : 0);
    openBitAt_ = kNone;
  }

  void putWord(uint64_t end) const {
    const size_t byte = (bits_ - 1) % NativeJtag::kPieceBits / 8;
    shifts_.put(wordBegin_, end, plugin::kItemData, tdi_[byte] | uint64_t{tdo_[byte]} << 8);
  }

  void endShift(uint64_t at) {
    showPiece(at, true);
    const uint64_t bitsOfCutWord = bits_ % 8;
    if (bitsOfCutWord != 0) putWord(at);
    shifts_.put(at, at + 1, plugin::kItemBoundary, bitsOfCutWord != 0 ? bitsOfCutWord : 8);
    bits_ = 0;
  }

  void cutShift(uint64_t at, uint64_t boundary) {
    emitText(pieceBegin_, at, NativeJtag::kRowErrors, NativeJtag::kClassIncompleteShift, bitCount(bits_));
    shifts_.put(boundary, boundary + 1, plugin::kItemBoundary, 0, plugin::kItemDamaged);
    bits_ = 0;
  }

  void showPiece(uint64_t end, bool last) {
    showLine(tdi_, end, last, NativeJtag::kRowTdi, NativeJtag::kRowTdiHex);
    showLine(tdo_, end, last, NativeJtag::kRowTdo, NativeJtag::kRowTdoHex);
  }

  void showLine(const PieceBytes& bytes, uint64_t end, bool last, uint32_t row, uint32_t hexRow) {
    if (bits_ <= NativeJtag::kMaxNumberBits) {
      const uint64_t number = numberOf(bytes);
      const uint32_t cls = instruction_ ? NativeJtag::kClassInstructionHex : NativeJtag::kClassDataHex;
      out_.emit(pieceBegin_, end, hexRow, cls, number);
      showText(end, row, std::format("{} 0x{:0{}X}", bitCount(bits_), number, (bits_ + 3) / 4));
      return;
    }
    const uint64_t first = (bits_ - 1) / NativeJtag::kPieceBits * NativeJtag::kPieceBits;
    const bool whole = last && first == 0;
    std::string text = whole ? bitCount(bits_) : rangeText(first, last);
    appendBytes(text, std::span(bytes).first((bits_ - first + 7) / 8));
    showText(end, row, text);
  }

  std::string rangeText(uint64_t first, bool last) const {
    const std::string from = display_text::withThousands(first);
    const std::string to = display_text::withThousands(bits_ - 1);
    const std::string range = first == bits_ - 1 ? std::format("bit {}", from) : std::format("bits {} to {}", from, to);
    return last ? std::format("{} of {}:", range, display_text::withThousands(bits_)) : std::format("{}:", range);
  }

  void showText(uint64_t end, uint32_t row, std::string_view text) {
    emitText(pieceBegin_, end, row, instruction_ ? NativeJtag::kClassInstruction : NativeJtag::kClassData, text);
  }

  void emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text) {
    out_.emitBytes(begin, end, row, cls, std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
  }

  plugin::Annotations& out_;
  plugin::StreamWriter shifts_;
  bool showBits_;

  TapTracker tap_;
  uint64_t stateSince_ = kNone;
  uint64_t trstLowSince_ = kNone;
  uint64_t srstLowSince_ = kNone;

  uint64_t openBitAt_ = kNone;
  ChainBit openBit_;

  bool instruction_ = false;
  uint64_t bits_ = 0;
  uint64_t pieceBegin_ = 0;
  uint64_t wordBegin_ = 0;
  PieceBytes tdi_{};
  PieceBytes tdo_{};
};

struct JtagLines {
  uint32_t tck = 0;
  std::array<uint32_t, 3> tmsTdiTdo{};
  std::optional<uint32_t> trst;
  std::optional<uint32_t> srst;
};

std::optional<uint64_t> walk(plugin::DecodeInput& input, const JtagLines& lines, JtagJob& job) {
  const auto clock = [&job](const auto& c) { job.clock(c.at(), c.sampled(0), {c.sampled(1), c.sampled(2)}); };
  const plugin::WatchedLine tck{lines.tck, plugin::Edge::rising};
  if (!lines.trst && !lines.srst) {
    return plugin::forEachChange(
        input, std::array{tck}, lines.tmsTdiTdo, [](uint32_t) { return true; },
        [&clock](const auto& c) {
          clock(c);
          return true;
        });
  }
  const auto setResetLines = [&](uint64_t at, bool trst, bool srst) {
    if (lines.trst) job.setTrst(at, !trst);
    if (lines.srst) job.setSrst(at, !srst);
  };
  const std::array watched{tck, plugin::WatchedLine{lines.trst.value_or(lines.tck), plugin::Edge::any},
                           plugin::WatchedLine{lines.srst.value_or(lines.tck), plugin::Edge::any}};
  return plugin::forEachChange(
      input, watched, lines.tmsTdiTdo,
      [&setResetLines](uint32_t levels) {
        setResetLines(0, (levels & 2u) != 0, (levels & 4u) != 0);
        return true;
      },
      [&](const auto& c) {
        setResetLines(c.at(), c.after(1), c.after(2));
        if (c.changed(0)) clock(c);
        return true;
      });
}

}

std::expected<void, std::string> NativeJtag::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto tck = job.channel("tck");
  const auto tms = job.channel("tms");
  const auto tdi = job.channel("tdi");
  const auto tdo = job.channel("tdo");
  if (!tck || !tms || !tdi || !tdo) return std::unexpected("JTAG needs TCK, TMS, TDI and TDO");
  const auto shifts = out.output(job, "shifts");
  if (!shifts) return std::unexpected(shifts.error());
  JtagJob jtag(out, *shifts, job.option("show_bits") == "yes");
  auto oldestOpen = [&jtag] { return jtag.oldestOpen(); };
  input.onProgress(oldestOpen);
  const JtagLines lines{*tck, {*tms, *tdi, *tdo}, job.channel("trst"), job.channel("srst")};
  if (const auto end = walk(input, lines, jtag)) jtag.finish(*end);
  return {};
}

}
