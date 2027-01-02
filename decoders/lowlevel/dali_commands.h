/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "bitoscope_decoder_cpp.h"

namespace bitoscope::decoders_lowlevel {

enum class DaliClass : uint32_t {
  bit,
  start,
  shortAddress,
  group,
  broadcast,
  unaddressed,
  specialAddress,
  addressByte,
  level,
  opcode,
  data,
  answerByte,
  deviceGroup,
  instance,
  instanceByte,
  instanceType,
  instanceGroup,
  eventInfo,
  yes,
  noAnswer,
  status,
  answeredLevel,
  deviceType,
  answeredShortAddress,
  value,
  wrongCode,
  powerDown,
  tooLong,
  notTwice,
  directLevel,
  unknownCommand,
  extendedCommand,
  deviceCommand,
  instanceCommand,
  specialDeviceCommand,
  event,
  reservedEvent,
  otherFrame,
};

enum class DaliReads : uint8_t { nothing, yesNo, level, value, status, type, shortAddress };

struct DaliSaid {
  uint32_t cls = 0;
  std::string name{};
  std::string text{};
  uint64_t number = 0;
  bool twice = false;
  DaliReads reads = DaliReads::nothing;
  std::optional<uint8_t> enables{};
};

std::vector<plugin::AnnotationClass> daliClasses();
DaliSaid daliGearCommand(uint8_t address, uint8_t data, std::optional<uint8_t> enabledType);
DaliSaid daliDeviceCommand(uint8_t address, uint8_t instance, uint8_t opcode);
DaliSaid daliOtherFrame(uint64_t bits);

}
