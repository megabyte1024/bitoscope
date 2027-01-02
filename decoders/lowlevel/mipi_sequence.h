/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mipi_lines.h"

namespace bitoscope::decoders_lowlevel {

enum class MipiCommand {
  registerZeroWrite,
  registerWrite,
  registerRead,
  extendedWrite,
  extendedRead,
  longWrite,
  longRead,
  other,
};

struct MipiCode {
  MipiCommand command = MipiCommand::other;
  uint32_t code = 0;
  uint32_t bits = 0;
};

std::optional<MipiCode> mipiCodeOf(uint32_t firstBits, uint32_t count);

enum class MipiPartKind { field, command, parity, busPark };

struct MipiPart {
  MipiPartKind kind = MipiPartKind::field;
  uint32_t tag = 0;
  uint32_t width = 1;
  bool fromTarget = false;
};

struct MipiRead {
  MipiPart part{};
  uint64_t begin = 0;
  uint64_t end = 0;
  uint32_t value = 0;
  MipiCode code{};
  uint32_t frameValue = 0;
  uint64_t frameBegin = 0;
  bool parityHolds = true;

  bool leftParked() const { return part.fromTarget && frameValue == 0 && value == 0; }
};

struct MipiFrameTags {
  uint32_t address = 0;
  uint32_t addressHigh = 0;
  uint32_t addressLow = 0;
  uint32_t addressParity = 0;
  uint32_t data = 0;
  uint32_t readData = 0;
  uint32_t dataParity = 0;
};

struct MipiTransfer {
  uint32_t addressBytes = 0;
  uint32_t dataBytes = 0;
  bool reads = false;
};

inline constexpr uint32_t kMipiCommandBits = 8;
inline constexpr uint32_t kMipiByteBits = 8;

class MipiSequence {
 public:
  void start(uint64_t begin);
  void stop();
  void resume(uint64_t begin) { lastBitBegin_ = begin; }
  void expect(MipiPart part) { parts_.push_back(part); }
  void expectFrame(uint32_t fieldTag, uint32_t parityTag, bool fromTarget = false);
  void expectTransfer(const MipiFrameTags& tags, const MipiTransfer& transfer);
  bool expects() const { return next_ < parts_.size(); }
  bool targetDrivesNext() const { return expects() && parts_[next_].fromTarget; }
  uint64_t lastBitBegin() const { return lastBitBegin_; }

  std::optional<MipiRead> take(const MipiBit& bit);

 private:
  std::vector<MipiPart> parts_;
  size_t next_ = 0;
  uint32_t count_ = 0;
  uint32_t value_ = 0;
  uint64_t begin_ = 0;
  uint32_t frameBits_ = 0;
  uint32_t frameValue_ = 0;
  uint32_t frameOnes_ = 0;
  uint64_t frameBegin_ = 0;
  uint64_t lastBitBegin_ = 0;
};

std::string mipiBytesText(std::span<const std::optional<uint8_t>> bytes);

}
