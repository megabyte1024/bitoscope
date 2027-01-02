/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

inline constexpr uint8_t kI3cRstDaa = 0x06;
inline constexpr uint8_t kI3cEntDaa = 0x07;
inline constexpr uint8_t kI3cFirstEnterHdr = 0x20;
inline constexpr uint8_t kI3cLastEnterHdr = 0x27;
inline constexpr uint8_t kI3cFirstDirect = 0x80;
inline constexpr uint8_t kI3cRstDaaDirect = 0x86;
inline constexpr uint8_t kI3cSetDasa = 0x87;
inline constexpr uint8_t kI3cSetNewDa = 0x88;

struct I3cCommand {
  uint8_t code = 0;
  std::string_view name;
  bool broadcastDefiningByte = false;
};

std::span<const I3cCommand> i3cCommands();

const I3cCommand* findI3cCommand(uint8_t code);

bool isVendorI3cCommand(uint8_t code);

}
