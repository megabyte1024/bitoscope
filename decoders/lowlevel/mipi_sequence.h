/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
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
};

inline constexpr uint32_t kMipiCommandBits = 8;

class MipiSequence {
 public:
  void start(uint64_t begin);
  void stop();
  void expect(MipiPart part) { parts_.push_back(part); }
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

}
