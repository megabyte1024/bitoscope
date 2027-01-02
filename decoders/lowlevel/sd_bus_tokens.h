/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace bitoscope::decoders_lowlevel {

enum class SdResponse { none, r1, r1b, r2, r3, r4, r5, r6, r7 };

inline constexpr std::array<std::string_view, 9> kSdResponseNames{"", "R1", "R1b", "R2", "R3", "R4", "R5", "R6", "R7"};

enum class SdData { none, read, write };

enum class SdLength { fixed, memory, set };

struct SdCommand {
  uint32_t index = 0;
  std::string_view name{};
  SdResponse response = SdResponse::none;
  SdData data = SdData::none;
  SdLength length = SdLength::fixed;
  uint32_t bytes = 0;
  bool multiple = false;
};

std::span<const SdCommand> sdCommands();

std::span<const SdCommand> sdApplicationCommands();

const SdCommand* findSdCommand(uint32_t index);

const SdCommand* findSdApplicationCommand(uint32_t index);

uint64_t sdNumber(std::span<const uint8_t> bits, size_t first, size_t count);

uint32_t sdCrc7(std::span<const uint8_t> bits);

uint16_t sdCrc16(uint16_t crc, bool bit);

SdResponse sdResponseByIndex(uint32_t index);

bool sdCrcMatches(std::span<const uint8_t> token, SdResponse kind);

std::string sdResponseText(std::span<const uint8_t> token, SdResponse kind);

}
