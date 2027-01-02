/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "bitoscope_decoder_cpp.h"
#include "jtag_tap.h"

namespace bitoscope::decoders_lowlevel {

inline constexpr uint32_t kShiftNumberBits = 64;
inline constexpr uint32_t kShiftPieceBits = 1024;

struct TapRows {
  uint32_t state;
  uint32_t tdi;
  uint32_t tdo;
  uint32_t tdiHex;
  uint32_t tdoHex;
  uint32_t tdiBits;
  uint32_t tdoBits;
  uint32_t errors;
};

struct TapClasses {
  uint32_t firstState;
  uint32_t instruction;
  uint32_t data;
  uint32_t instructionHex;
  uint32_t dataHex;
  uint32_t incompleteShift;
  uint32_t bit;
};

struct TapIds {
  TapRows rows;
  TapClasses classes;
};

void addStateAndShiftClasses(plugin::DecoderDeclaration& declaration, const TapIds& ids);
void addShiftedBitClass(plugin::DecoderDeclaration& declaration, const TapIds& ids);
plugin::DecoderOutput shiftsOutput();

struct ChainBit {
  bool tdi = false;
  bool tdo = false;
};

class TapReading {
 public:
  TapReading(plugin::Annotations& out, plugin::StreamWriter shifts, const TapIds& ids, bool showBits)
      : out_(out), shifts_(shifts), ids_(ids), showBits_(showBits) {}

  void clock(uint64_t at, bool tms, std::optional<ChainBit> bit);
  void reset(uint64_t at);
  std::optional<TapState> state() const { return tap_.state(); }
  void cut(uint64_t at);
  void leave(uint64_t at);
  void park(uint64_t at, std::span<const TapState> states);
  void resume(uint64_t at);
  uint64_t oldestOpen() const;
  void finish(uint64_t end);

 private:
  using PieceBytes = std::array<uint8_t, kShiftPieceBits / 8>;

  static constexpr uint64_t kNone = UINT64_MAX;

  void enterState(uint64_t at, std::optional<TapState> left);
  void showState(TapState state, uint64_t end);
  void takeBit(uint64_t at, ChainBit bit, bool instruction);
  void endBit(uint64_t at);
  void putWord(uint64_t end) const;
  void endShift(uint64_t at);
  void cutShift(uint64_t at, uint64_t boundary);
  void showPiece(uint64_t end, bool last);
  void showLine(const PieceBytes& bytes, uint64_t end, bool last, uint32_t row, uint32_t hexRow);
  std::string rangeText(uint64_t first, bool last) const;
  void showText(uint64_t end, uint32_t row, std::string_view text);
  void emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text);

  plugin::Annotations& out_;
  plugin::StreamWriter shifts_;
  TapIds ids_;
  bool showBits_;

  TapTracker tap_;
  uint64_t stateSince_ = kNone;

  uint64_t openBitAt_ = kNone;
  ChainBit openBit_;

  bool instruction_ = false;
  uint64_t bits_ = 0;
  uint64_t pieceBegin_ = 0;
  uint64_t wordBegin_ = 0;
  PieceBytes tdi_{};
  PieceBytes tdo_{};
};

}
