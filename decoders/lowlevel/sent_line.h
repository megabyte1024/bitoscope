/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "sent_pulse.h"
#include "sent_search.h"
#include "sent_serial.h"

namespace bitoscope::decoders_lowlevel {

enum class SentFormat : uint8_t { nibbles, twoChannels, secureSensor, highSpeed };

struct SentSetup {
  explicit SentSetup(const plugin::DecodeJob& job);
  uint64_t lateSamples() const;

  SentReading reading;
  SentFormat format = SentFormat::nibbles;
  bool serialMessages = true;
};

class SentLine {
 public:
  SentLine(const SentSetup& setup, plugin::Annotations& out, plugin::StreamWriter messages)
      : setup_(setup), out_(out), messages_(messages), search_(setup.reading) {}
  SentLine(const SentLine&) = delete;
  SentLine& operator=(const SentLine&) = delete;

  void fall(uint64_t at);
  uint64_t oldestOpenAt(uint64_t position);
  void finish(uint64_t end);

 private:
  void advance(uint64_t position);
  void take(const SentPulse& pulse);
  void readNibble(const SentPulse& pulse);
  void readBehindCrc(const SentPulse& pulse);
  void beginMessage(const SentPulse& calibration);
  void endMessage(const SentPulse& crc);
  void cutMessage(uint64_t at);
  void breakMessage(uint64_t at);
  void noCalibration(const SentPulse& behindCrc);
  void loseMessages();
  bool isCalibrationWithoutPause(const SentPulse& behindCrc) const;
  bool mayBeCalibration(const SentPulse& pulse) const;
  void emitText(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view text);

  const SentSetup setup_;
  plugin::Annotations& out_;
  plugin::StreamWriter messages_;

  std::optional<uint64_t> lastFall_;
  bool quiet_ = false;
  bool searching_ = true;
  SentSearch search_;

  size_t dataNibbles_ = 0;
  uint64_t calibration_ = 0;
  uint64_t messageBegin_ = 0;
  std::vector<uint8_t> nibbles_;
  uint64_t lastDataBegin_ = 0;
  bool messageRead_ = false;
  std::optional<SentPulse> behindCrc_;
  SentSerialChannel serial_;
};

}
