/*
 * SPDX-License-Identifier: MIT
 */

#include "sd_bus_tokens.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace bitoscope::decoders_lowlevel {

namespace {

using enum SdResponse;

constexpr SdCommand answered(uint32_t index, std::string_view name, SdResponse response) {
  return {.index = index, .name = name, .response = response};
}

constexpr SdCommand reading(uint32_t index, std::string_view name, SdLength length, uint32_t bytes,
                            bool multiple = false) {
  return {index, name, r1, SdData::read, length, bytes, multiple};
}

constexpr SdCommand writing(uint32_t index, std::string_view name, SdLength length, uint32_t bytes,
                            bool multiple = false) {
  return {index, name, r1, SdData::write, length, bytes, multiple};
}

constexpr auto kCommands = std::to_array<SdCommand>({
    answered(0, "GO_IDLE_STATE", none),
    answered(2, "ALL_SEND_CID", r2),
    answered(3, "SEND_RELATIVE_ADDR", r6),
    answered(4, "SET_DSR", none),
    answered(5, "IO_SEND_OP_COND", r4),
    reading(6, "SWITCH_FUNC", SdLength::fixed, 64),
    answered(7, "SELECT_CARD", r1b),
    answered(8, "SEND_IF_COND", r7),
    answered(9, "SEND_CSD", r2),
    answered(10, "SEND_CID", r2),
    answered(11, "VOLTAGE_SWITCH", r1),
    answered(12, "STOP_TRANSMISSION", r1b),
    answered(13, "SEND_STATUS", r1),
    answered(15, "GO_INACTIVE_STATE", none),
    answered(16, "SET_BLOCKLEN", r1),
    reading(17, "READ_SINGLE_BLOCK", SdLength::memory, 0),
    reading(18, "READ_MULTIPLE_BLOCK", SdLength::memory, 0, true),
    reading(19, "SEND_TUNING_BLOCK", SdLength::fixed, 64),
    answered(20, "SPEED_CLASS_CONTROL", r1b),
    answered(23, "SET_BLOCK_COUNT", r1),
    writing(24, "WRITE_BLOCK", SdLength::memory, 0),
    writing(25, "WRITE_MULTIPLE_BLOCK", SdLength::memory, 0, true),
    writing(27, "PROGRAM_CSD", SdLength::fixed, 16),
    answered(28, "SET_WRITE_PROT", r1b),
    answered(29, "CLR_WRITE_PROT", r1b),
    reading(30, "SEND_WRITE_PROT", SdLength::fixed, 4),
    answered(32, "ERASE_WR_BLK_START", r1),
    answered(33, "ERASE_WR_BLK_END", r1),
    answered(38, "ERASE", r1b),
    writing(42, "LOCK_UNLOCK", SdLength::set, 0),
    reading(48, "READ_EXTR_SINGLE", SdLength::fixed, 512),
    writing(49, "WRITE_EXTR_SINGLE", SdLength::fixed, 512),
    answered(52, "IO_RW_DIRECT", r5),
    answered(53, "IO_RW_EXTENDED", r5),
    answered(55, "APP_CMD", r1),
    reading(56, "GEN_CMD", SdLength::set, 0),
});

constexpr auto kApplicationCommands = std::to_array<SdCommand>({
    answered(6, "SET_BUS_WIDTH", r1),
    reading(13, "SD_STATUS", SdLength::fixed, 64),
    reading(22, "SEND_NUM_WR_BLOCKS", SdLength::fixed, 4),
    answered(23, "SET_WR_BLK_ERASE_COUNT", r1),
    answered(41, "SD_SEND_OP_COND", r3),
    answered(42, "SET_CLR_CARD_DETECT", r1),
    reading(51, "SEND_SCR", SdLength::fixed, 8),
});

constexpr uint32_t kRegisterIndex = 0x3F;

struct StatusBit {
  uint32_t bit = 0;
  std::string_view name{};
};

constexpr auto kStatusErrors = std::to_array<StatusBit>({{31, "OUT_OF_RANGE"},
                                                         {30, "ADDRESS_ERROR"},
                                                         {29, "BLOCK_LEN_ERROR"},
                                                         {28, "ERASE_SEQ_ERROR"},
                                                         {27, "ERASE_PARAM"},
                                                         {26, "WP_VIOLATION"},
                                                         {24, "LOCK_UNLOCK_FAILED"},
                                                         {23, "COM_CRC_ERROR"},
                                                         {22, "ILLEGAL_COMMAND"},
                                                         {21, "CARD_ECC_FAILED"},
                                                         {20, "CC_ERROR"},
                                                         {19, "ERROR"},
                                                         {16, "CSD_OVERWRITE"},
                                                         {15, "WP_ERASE_SKIP"},
                                                         {3, "AKE_SEQ_ERROR"}});

std::string statusText(uint32_t status) {
  constexpr std::array<std::string_view, 9> kStates{"idle", "ready", "ident", "stby", "tran",
                                                    "data", "rcv",   "prg",   "dis"};
  const uint32_t state = status >> 9 & 15u;
  std::string text =
      state < kStates.size() ? std::string(kStates[state]) : std::format("state {}", state);
  for (const StatusBit& error : kStatusErrors) {
    if ((status >> error.bit & 1u) != 0) text += std::format(", {}", error.name);
  }
  return text;
}

std::string publishedAddressText(uint32_t content) {
  const uint32_t low = content & 0xFFFF;
  const uint32_t status = (low & 0x1FFF) | (low >> 15 & 1u) << 23 | (low >> 14 & 1u) << 22 | (low >> 13 & 1u) << 19;
  return std::format("RCA 0x{:04X}, {}", content >> 16, statusText(status));
}

std::string operatingConditionText(uint32_t ocr) {
  const bool ready = (ocr >> 31) != 0;
  const bool highCapacity = ready && (ocr >> 30 & 1u) != 0;
  return std::format("OCR 0x{:08X}, {}{}", ocr, ready ? "ready" : "busy", highCapacity ? ", high capacity" : "");
}

std::string interfaceConditionText(uint32_t content) {
  const uint32_t voltage = content >> 8 & 15u;
  const std::string volts = voltage == 1 ? std::string("2.7-3.6 V") : std::format("0x{:X}", voltage);
  return std::format("voltage {}, check pattern 0x{:02X}", volts, content & 0xFF);
}

}

std::span<const SdCommand> sdCommands() { return kCommands; }

std::span<const SdCommand> sdApplicationCommands() { return kApplicationCommands; }

const SdCommand* findSdCommand(uint32_t index) {
  const auto found = std::ranges::find(kCommands, index, &SdCommand::index);
  return found == kCommands.end() ? nullptr : &*found;
}

const SdCommand* findSdApplicationCommand(uint32_t index) {
  const auto found = std::ranges::find(kApplicationCommands, index, &SdCommand::index);
  return found == kApplicationCommands.end() ? nullptr : &*found;
}

uint64_t sdNumber(std::span<const uint8_t> bits, size_t first, size_t count) {
  uint64_t number = 0;
  for (const uint8_t bit : bits.subspan(first, count)) number = number << 1 | bit;
  return number;
}

uint32_t sdCrc7(std::span<const uint8_t> bits) {
  uint32_t crc = 0;
  for (const uint8_t bit : bits) {
    const bool feedback = ((crc >> 6 ^ bit) & 1u) != 0;
    crc = (crc << 1 & 0x7F) ^ (feedback ? 0x09u : 0u);
  }
  return crc;
}

uint16_t sdCrc16(uint16_t crc, bool bit) {
  const bool feedback = (crc >> 15 != 0) != bit;
  return static_cast<uint16_t>(static_cast<uint16_t>(crc << 1) ^ (feedback ? 0x1021u : 0u));
}

SdResponse sdResponseByIndex(uint32_t index) {
  switch (index) {
    case 3: return r6;
    case 8: return r7;
    case kRegisterIndex: return r3;
    default: return r1;
  }
}

bool sdCrcMatches(std::span<const uint8_t> token, SdResponse kind) {
  if (kind == r2) return sdCrc7(token.subspan(8, 120)) == sdNumber(token, 128, 7);
  if (kind == r3 || kind == r4) return sdNumber(token, 2, 6) == kRegisterIndex && sdNumber(token, 40, 7) == 0x7F;
  return sdCrc7(token.first(40)) == sdNumber(token, 40, 7);
}

std::string sdResponseText(std::span<const uint8_t> token, SdResponse kind) {
  if (kind == r2) {
    std::string text = "0x";
    for (size_t at = 8; at < 128; at += 8) text += std::format("{:02X}", sdNumber(token, at, 8));
    return text;
  }
  const auto content = static_cast<uint32_t>(sdNumber(token, 8, 32));
  switch (kind) {
    case r1: return statusText(content);
    case r1b: return statusText(content);
    case r3: return operatingConditionText(content);
    case r6: return publishedAddressText(content);
    case r7: return interfaceConditionText(content);
    default: return std::format("0x{:08X}", content);
  }
}

}
