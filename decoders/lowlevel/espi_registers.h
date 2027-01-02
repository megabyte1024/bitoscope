/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

struct EspiRegister {
  uint32_t cls = 0;
  std::string_view name{};
};

struct EspiGeneralCapabilities {
  bool crcOn = false;
  bool alertOnPin = false;
  std::optional<uint32_t> width{};
  std::string_view crcText{};
  std::string_view modeText{};
};

EspiRegister espiRegisterOf(uint16_t address);
EspiGeneralCapabilities espiGeneralCapabilities(uint32_t value);
std::string espiStatusWords(uint16_t status);

}
