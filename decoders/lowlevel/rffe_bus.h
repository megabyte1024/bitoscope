/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "bitoscope_decoder_cpp.h"
#include "mipi_lines.h"
#include "mipi_sequence.h"

namespace bitoscope::decoders_lowlevel {

class RffeBus final : public MipiListener {
 public:
  RffeBus(plugin::Annotations& out, bool showBits) : out_(out), showBits_(showBits) {}

  bool targetDrivesNext() const override { return sequence_.targetDrivesNext(); }
  void sequenceStart(uint64_t begin, uint64_t end) override;
  void bit(const MipiBit& bit) override;
  void rest(uint64_t at) override;

  uint64_t oldestOpen() const { return sequence_.expects() ? begin_ : UINT64_MAX; }

 private:
  struct Request {
    uint32_t target = 0;
    uint32_t commandClass = 0;
    uint32_t address = 0;
    bool longAddress = false;
    std::vector<std::optional<uint8_t>> data{};
    std::optional<uint8_t> mask{};
    bool broken = false;
  };

  void field(const MipiRead& read);
  void command(const MipiRead& read);
  void parity(const MipiRead& read);
  void busPark(const MipiRead& read);
  void expectDataFrame(uint32_t tag, bool fromTarget = false);
  void expectAddressFrame(uint32_t tag);
  void expectCountedFrames(uint32_t count);
  void tellOperation(uint64_t end);
  std::string operationText() const;
  void cut(uint64_t at);

  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value = 0) {
    out_.emit(begin, end, row, cls, value);
  }

  plugin::Annotations& out_;
  bool showBits_;
  MipiSequence sequence_;
  uint64_t begin_ = 0;
  Request request_{};
};

}
