/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_registers.h"

#include <algorithm>
#include <array>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using N = NativeEspi;

constexpr uint16_t kAddressBits = 0x0FFC;
constexpr uint16_t kFirstPlatformRegister = 0x800;

struct Named {
  uint16_t address;
  uint32_t cls;
  std::string_view name;
};

constexpr std::array<Named, 9> kRegisters{{
    {0x004, N::kClassDeviceId, "Device identification"},
    {0x008, N::kClassGeneral, "General capabilities"},
    {0x010, N::kClassChannel0, "Channel 0 capabilities"},
    {0x020, N::kClassChannel1, "Channel 1 capabilities"},
    {0x030, N::kClassChannel2, "Channel 2 capabilities"},
    {0x040, N::kClassChannel3, "Channel 3 capabilities"},
    {0x044, N::kClassChannel3Second, "Channel 3 capabilities 2"},
    {0x048, N::kClassChannel3Third, "Channel 3 capabilities 3"},
    {0x04C, N::kClassChannel3Fourth, "Channel 3 capabilities 4"},
}};

constexpr std::array<std::string_view, 16> kStatusBits{
    "PC_FREE",      "NP_FREE",       "VWIRE_FREE", "OOB_FREE",      "PC_AVAIL",       "NP_AVAIL",
    "VWIRE_AVAIL",  "OOB_AVAIL",     "FLASH_C_FREE", "FLASH_NP_FREE", "bit 10",       "bit 11",
    "FLASH_C_AVAIL", "FLASH_NP_AVAIL", "bit 14",   "bit 15"};

}

EspiRegister espiRegisterOf(uint16_t address) {
  const auto at = static_cast<uint16_t>(address & kAddressBits);
  const auto known = std::ranges::find(kRegisters, at, &Named::address);
  if (known != kRegisters.end()) return {known->cls, known->name};
  if (at >= kFirstPlatformRegister) return {N::kClassPlatformRegister, "Platform register"};
  return {N::kClassReservedRegister, "Reserved register"};
}

EspiGeneralCapabilities espiGeneralCapabilities(uint32_t value) {
  constexpr std::array<std::string_view, 4> kModes{"single I/O", "dual I/O", "quad I/O", "reserved I/O"};
  constexpr uint32_t kReservedMode = 3;
  const uint32_t mode = value >> 26 & 3u;
  EspiGeneralCapabilities capabilities;
  capabilities.crcOn = (value >> 31) != 0;
  capabilities.alertOnPin = (value >> 28 & 1u) != 0;
  if (mode != kReservedMode) capabilities.width = 1u << mode;
  capabilities.crcText = capabilities.crcOn ? "CRC on" : "CRC off";
  capabilities.modeText = kModes[mode];
  return capabilities;
}

std::string espiStatusWords(uint16_t status) {
  std::string words;
  for (uint32_t bit = 0; bit < kStatusBits.size(); ++bit) {
    if ((status >> bit & 1u) == 0) continue;
    if (!words.empty()) words += ' ';
    words += kStatusBits[bit];
  }
  return words.empty() ? "none" : words;
}

}
