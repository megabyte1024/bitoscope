/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>

namespace bitoscope::decoders_lowlevel {

enum class EspiContent : uint8_t {
  none,
  posted,
  nonPosted,
  completion,
  oob,
  flash,
  wires,
  status,
  registerAddress,
  registerWrite,
  registerValue,
  ioAddress,
  ioWrite,
  memoryAddress,
  memoryWrite,
  data
};

enum class EspiField : uint8_t {
  opcode,
  address,
  registerAddress,
  registerValue,
  data,
  cycleType,
  tag,
  length,
  packetAddress32,
  packetAddress64,
  packetData,
  messageCode,
  messageBytes,
  wireCount,
  wireIndex,
  wireData,
  response,
  status,
  crc
};

struct EspiStep {
  EspiField field = EspiField::crc;
  uint32_t bytes = 1;
};

struct EspiCommand {
  uint32_t index = 0;
  EspiContent sent = EspiContent::none;
  EspiContent answered = EspiContent::none;
  uint32_t bytes = 0;
  bool reset = false;
  bool targetFlash = false;
};

std::optional<EspiCommand> espiCommandOf(uint8_t opcode);

}
