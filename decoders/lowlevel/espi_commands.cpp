/*
 * SPDX-License-Identifier: MIT
 */

#include "espi_commands.h"

#include <algorithm>
#include <array>

#include "native_espi.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using C = EspiContent;

struct Row {
  uint8_t opcode;
  C sent;
  C answered;
};

constexpr std::array<Row, 15> kCommands{{
    {0x00, C::posted, C::none},
    {0x01, C::none, C::posted},
    {0x02, C::nonPosted, C::completion},
    {0x03, C::none, C::nonPosted},
    {0x04, C::wires, C::none},
    {0x05, C::none, C::wires},
    {0x06, C::oob, C::none},
    {0x07, C::none, C::oob},
    {0x08, C::completion, C::none},
    {0x09, C::none, C::flash},
    {0x0A, C::flash, C::none},
    {0x0B, C::none, C::completion},
    {0x21, C::registerAddress, C::registerValue},
    {0x22, C::registerWrite, C::none},
    {0x25, C::none, C::status},
}};

constexpr uint8_t kPutFlashNonPosted = 0x0A;
constexpr uint8_t kReset = 0xFF;
constexpr uint32_t kFirstShortIndex = kCommands.size();

constexpr std::array<Row, 4> kShortCommands{{
    {0x40, C::ioAddress, C::data},
    {0x44, C::ioWrite, C::none},
    {0x48, C::memoryAddress, C::data},
    {0x4C, C::memoryWrite, C::none},
}};

static_assert(kFirstShortIndex + kShortCommands.size() + 1 == NativeEspi::kCommands);

constexpr std::array<uint32_t, 4> kShortBytes{1, 2, 0, 4};

}

std::optional<EspiCommand> espiCommandOf(uint8_t opcode) {
  if (opcode == kReset) return EspiCommand{.index = NativeEspi::kCommands - 1, .reset = true};
  const auto whole = std::ranges::find(kCommands, opcode, &Row::opcode);
  if (whole != kCommands.end()) {
    return EspiCommand{.index = static_cast<uint32_t>(whole - kCommands.begin()),
                       .sent = whole->sent,
                       .answered = whole->answered,
                       .targetFlash = opcode == kPutFlashNonPosted};
  }
  const auto base = static_cast<uint8_t>(opcode & ~3u);
  const auto part = std::ranges::find(kShortCommands, base, &Row::opcode);
  const uint32_t bytes = kShortBytes[opcode & 3u];
  if (part == kShortCommands.end() || bytes == 0) return std::nullopt;
  return EspiCommand{.index = kFirstShortIndex + static_cast<uint32_t>(part - kShortCommands.begin()),
                     .sent = part->sent,
                     .answered = part->answered,
                     .bytes = bytes};
}

}
