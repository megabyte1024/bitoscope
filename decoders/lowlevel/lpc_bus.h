/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

class LpcBus {
 public:
  LpcBus(plugin::Annotations& out, uint64_t restSamples) : out_(out), restSamples_(restSamples) {}

  void clock(uint64_t at, bool frameHigh, uint8_t lad);
  void frameRose(uint64_t at);
  void advance(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  enum class What { type, idsel, address, channel, size, firmwareSize, tar, sync, data };
  struct Step {
    What what = What::tar;
    uint32_t clocks = 1;
  };
  struct LowFrame {
    uint64_t begin = 0;
    uint64_t clocks = 0;
    uint8_t value = 0;
  };
  struct Cycle {
    uint64_t begin = 0;
    uint8_t start = 0;
    uint32_t kind = 0;
    uint32_t address = 0;
    uint32_t addressNibbles = 0;
    uint32_t idsel = 0;
    uint32_t channel = 0;
    bool terminalCount = false;
    uint32_t bytes = 1;
    std::vector<uint8_t> moved{};
    bool more = false;
    bool errorSync = false;
  };

  void startCycle(uint64_t at);
  void step(uint64_t begin, uint64_t end, uint8_t lad);
  void finishStep(const Step& done, uint64_t end);
  void typeRead(uint64_t end);
  void sizeRead(uint64_t end, uint32_t bytes);
  void channelRead(uint64_t end);
  void syncClock(uint64_t begin, uint64_t end, uint8_t lad);
  void synced(uint64_t begin, uint64_t end, uint8_t code);
  void dataRead(uint64_t end);
  void expectTransfer();
  void expect(What what, uint32_t clocks = 1) { steps_.push_back({what, clocks}); }
  void reserved(uint64_t end, uint32_t cls, uint64_t value);
  void tell(uint64_t end, bool noSync = false);
  std::string cycleText(bool noSync) const;
  void drop();

  bool isDma() const;
  bool hostSendsDataFirst() const;

  void emit(uint64_t end, uint32_t cls, uint64_t value = 0) { emitFrom(stepBegin_, end, cls, value); }
  void emitFrom(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value = 0);
  void error(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value = 0);

  plugin::Annotations& out_;
  uint64_t restSamples_;
  std::optional<uint64_t> lastRise_{};
  uint64_t lastBegin_ = 0;
  bool rested_ = false;
  LowFrame low_{};
  bool open_ = false;
  Cycle cycle_{};
  std::vector<Step> steps_{};
  size_t next_ = 0;
  uint32_t stepClocks_ = 0;
  uint64_t stepBegin_ = 0;
  uint64_t value_ = 0;
  uint64_t waits_ = 0;
  uint32_t undriven_ = 0;
  bool longWait_ = false;
};

}
