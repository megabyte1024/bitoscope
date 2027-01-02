/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "espi_commands.h"

namespace bitoscope::decoders_lowlevel {

struct EspiPacket {
  uint32_t cls = 0;
  uint8_t type = 0;
  uint32_t tag = 0;
  uint32_t length = 0;
  uint64_t address = 0;
  uint8_t code = 0;
  uint32_t specific = 0;
  std::vector<uint8_t> data{};
};

std::optional<uint32_t> espiCycleClass(EspiContent content, uint8_t type);
std::vector<EspiStep> espiStepsAfterLength(const EspiPacket& packet);
void espiPacketParts(const EspiPacket& packet, bool targetFlash, std::vector<std::string>& parts);
std::string espiHexBytes(std::span<const uint8_t> bytes);

}
