/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "espi_output.h"
#include "espi_transaction.h"

namespace bitoscope::decoders_lowlevel {

class EspiLink {
 public:
  struct Setup {
    std::optional<uint32_t> width{};
    uint8_t lines = 3;
    bool alertPin = false;
    uint64_t restSamples = 0;
    uint64_t lateSamples = 0;
  };

  EspiLink(plugin::Annotations& out, const Setup& setup)
      : out_(out), setup_(setup), width_(setup.width), provesWidth_(!setup.width) {}

  void startInReset() { inReset_ = true; }
  void select(uint64_t at);
  void release(uint64_t at);
  void clock(uint64_t at, uint8_t io);
  void ioFell(uint64_t at);
  void alertFell(uint64_t at);
  void resetChanged(uint64_t at, bool high);
  void advance(uint64_t position);
  uint64_t oldestOpen() const;

 private:
  struct Held {
    uint64_t begin = 0;
    uint64_t end = 0;
    uint8_t io = 0;
  };
  struct Selected {
    uint64_t at = 0;
    std::optional<uint64_t> begin{};
    uint64_t lastRise = 0;
    bool over = false;
    std::optional<EspiTransaction> reader{};
    std::vector<EspiTransaction> candidates{};
    std::vector<Held> held{};
  };

  uint64_t earliestFirstBit(uint64_t selected, uint64_t position) const;
  void start(Selected& selected, uint64_t at);
  void prove(Selected& selected, const Held& now, uint64_t at);
  void adopt(Selected& selected, uint32_t width, uint64_t at);
  void giveUpProof(Selected& selected, uint64_t at);
  void finish(Selected& selected, uint64_t at, uint64_t end);
  void apply(const EspiSettings& settings);
  void busEvent(uint64_t at, uint32_t cls);

  EspiOutput out_;
  Setup setup_;
  EspiCrcCheck crc_{};
  std::optional<uint32_t> width_;
  bool provesWidth_;
  bool doubted_ = false;
  bool alertOnPin_ = false;
  bool inReset_ = false;
  uint64_t position_ = 0;
  std::optional<Selected> selected_{};
};

}
