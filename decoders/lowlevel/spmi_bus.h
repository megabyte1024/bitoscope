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
#include "spmi_arbitration.h"

namespace bitoscope::decoders_lowlevel {

struct SpmiCommand;

class SpmiBus final : public MipiListener {
 public:
  SpmiBus(plugin::Annotations& out, bool showBits) : out_(out), showBits_(showBits) {}

  bool targetDrivesNext() const override { return sequence_.targetDrivesNext(); }
  void clockStarts(uint64_t at, bool sdataBefore) override;
  void sequenceStart(uint64_t begin, uint64_t end) override;
  void bit(const MipiBit& bit) override;
  void rest(uint64_t at) override;
  uint64_t oldestOpen() const override;

 private:
  struct Request {
    uint32_t device = 0;
    const SpmiCommand* command = nullptr;
    uint32_t address = 0;
    std::vector<std::optional<uint8_t>> data{};
    bool broken = false;
  };

  void sequenceBit(const MipiBit& bit);
  void field(const MipiRead& read);
  void command(const MipiRead& read);
  void parity(const MipiRead& read);
  void busPark(const MipiRead& read);
  void tellOperation(uint64_t end);
  std::string operationText() const;
  void cut(uint64_t at);

  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value = 0) {
    out_.emit(begin, end, row, cls, value);
  }

  plugin::Annotations& out_;
  bool showBits_;
  MipiSequence sequence_;
  SpmiArbitration arbitration_;
  uint64_t begin_ = 0;
  uint64_t openSince_ = 0;
  Request request_{};
  bool idle_ = false;
  bool acknowledgePossible_ = false;
  bool acknowledging_ = false;
};

}
