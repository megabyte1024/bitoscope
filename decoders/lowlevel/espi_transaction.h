/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "espi_commands.h"
#include "espi_output.h"
#include "espi_packets.h"

namespace bitoscope::decoders_lowlevel {

struct EspiSettings {
  std::optional<uint32_t> width{};
  std::optional<bool> crcOn{};
  std::optional<bool> alertOnPin{};
};

enum class EspiProof : uint8_t { open, proven, disproven };

class EspiTransaction {
 public:
  struct Setup {
    uint32_t width = 1;
    uint8_t lines = 3;
    EspiOutput* out = nullptr;
    EspiCrcCheck* crc = nullptr;
  };

  EspiTransaction(const Setup& setup, uint64_t begin) : setup_(setup), begin_(begin) {}

  void clock(uint64_t begin, uint64_t end, uint8_t io);
  void cut(uint64_t end);

  uint32_t width() const { return setup_.width; }
  EspiProof proof() const { return proof_; }
  bool suspect() const { return suspect_; }
  const EspiSettings& settings() const { return settings_; }

 private:
  enum class Phase : uint8_t { command, turnAround, response, reset, done };

  void byte(uint64_t begin, uint64_t end, uint8_t value);
  void turnAround(uint64_t begin, uint64_t end, uint8_t io);
  void resetClock(uint8_t io);
  void finishField(EspiField field, uint64_t end);
  void opcodeRead(uint64_t end);
  void resetRead(uint64_t end);
  void expectSent(EspiContent content);
  void expectPacket(EspiContent content);
  void insertNext(const std::vector<EspiStep>& steps);
  void cycleTypeRead(uint64_t end);
  void lengthRead(uint64_t end);
  void shortDataRead(uint64_t end);
  void registerRead(uint64_t end);
  void wireDataRead(uint64_t end);
  void responseByte(uint64_t begin, uint64_t end, uint8_t value);
  void accepted(uint8_t response, uint64_t end);
  void statusRead(uint64_t end);
  void crcRead(uint64_t end);
  void addPacketParts();
  void tell(uint64_t end);
  void unknown(uint64_t begin, uint64_t end, uint32_t cls, uint64_t value);
  void disprove() { proof_ = EspiProof::disproven; }

  void field(uint32_t cls, uint64_t value, uint64_t end);
  void emit(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, uint64_t value);
  void text(uint64_t begin, uint64_t end, uint32_t row, uint32_t cls, std::string_view words);

  Setup setup_;
  uint64_t begin_;
  Phase phase_ = Phase::command;
  EspiProof proof_ = EspiProof::open;
  bool suspect_ = false;

  uint32_t clocks_ = 0;
  bool allHigh_ = true;
  uint64_t lastClockBegin_ = 0;
  uint64_t byteBegin_ = 0;
  uint32_t byte_ = 0;
  uint32_t bits_ = 0;
  uint32_t turnClocks_ = 0;
  uint64_t turnBegin_ = 0;

  std::vector<EspiStep> steps_{{EspiField::opcode, 1}};
  size_t next_ = 0;
  uint32_t taken_ = 0;
  uint64_t fieldBegin_ = 0;
  uint64_t value_ = 0;
  uint8_t crc_ = 0;
  uint32_t waits_ = 0;
  uint64_t waitBegin_ = 0;

  EspiCommand command_{};
  uint8_t opcode_ = 0;
  EspiContent content_ = EspiContent::none;
  std::optional<EspiPacket> packet_{};
  uint64_t address_ = 0;
  std::vector<uint8_t> data_{};
  uint64_t wireBegin_ = 0;
  uint8_t wireIndex_ = 0;
  std::vector<std::string> parts_{};
  bool wrongCrc_ = false;
  EspiSettings settings_{};
  EspiSettings written_{};
};

}
