/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

struct MipiBit {
  uint64_t begin = 0;
  uint64_t end = 0;
  bool level = false;
};

class MipiListener {
 public:
  virtual ~MipiListener() = default;

  virtual bool targetDrivesNext() const = 0;
  virtual void sequenceStart(uint64_t begin, uint64_t end) = 0;
  virtual void bit(const MipiBit& bit) = 0;
  virtual void rest(uint64_t at) = 0;
  virtual uint64_t oldestOpen() const = 0;
  virtual void clockStarts(uint64_t, bool) {}
};

class MipiLines {
 public:
  MipiLines(MipiListener& listener, uint64_t restSamples) : listener_(listener), restSamples_(restSamples) {}

  void change(uint64_t at, bool sclkWas, bool sdataWas, bool sclkNow, bool sdataNow);
  void advance(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  void clockRose(uint64_t at, bool sdataBefore);
  void clockFell(uint64_t at, bool sdataBefore);
  void dataChangedWhileClockLow(uint64_t at, bool level);

  MipiListener& listener_;
  uint64_t restSamples_;
  uint64_t lastChange_ = 0;
  bool rested_ = false;
  std::optional<uint64_t> pulse_;
  std::optional<uint64_t> clockRise_;
  bool waitsForNextRise_ = false;
};

std::expected<void, std::string> decodeMipiLines(std::string_view protocol, const plugin::DecodeJob& job,
                                                 plugin::DecodeInput& input, MipiListener& listener);

}
