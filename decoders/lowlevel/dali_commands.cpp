/*
 * SPDX-License-Identifier: MIT
 */

#include "dali_commands.h"

#include <array>
#include <format>
#include <span>

#include "native_dali.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::ValueFormat;

namespace {

constexpr uint32_t kGearCodes = 100;
constexpr uint32_t kLedCodes = 400;
constexpr uint32_t kColorCodes = 700;
constexpr uint32_t kSpecialCodes = 1'000;
constexpr uint32_t kInstanceCodes = 1'300;

constexpr uint8_t kFirstExtended = 0xE0;
constexpr uint8_t kLastExtended = 0xFE;
constexpr uint8_t kLedModules = 6;
constexpr uint8_t kColorControl = 8;

enum class Data : uint8_t { none, number, hex, address, whom };

struct Command {
  uint8_t first = 0;
  uint8_t count = 1;
  std::string_view name;
  bool twice = false;
  DaliReads reads = DaliReads::nothing;
};

struct Special {
  uint8_t address = 0;
  std::string_view name;
  Data data = Data::none;
  bool twice = false;
  DaliReads reads = DaliReads::nothing;
};

constexpr auto kTwice = true;
constexpr auto kOnce = false;
using R = DaliReads;

constexpr auto kGear = std::to_array<Command>({
    {0x00, 1, "OFF"},
    {0x01, 1, "UP"},
    {0x02, 1, "DOWN"},
    {0x03, 1, "STEP UP"},
    {0x04, 1, "STEP DOWN"},
    {0x05, 1, "RECALL MAX LEVEL"},
    {0x06, 1, "RECALL MIN LEVEL"},
    {0x07, 1, "STEP DOWN AND OFF"},
    {0x08, 1, "ON AND STEP UP"},
    {0x09, 1, "ENABLE DAPC SEQUENCE"},
    {0x0A, 1, "GO TO LAST ACTIVE LEVEL"},
    {0x10, 16, "GO TO SCENE"},
    {0x20, 1, "RESET", kTwice},
    {0x21, 1, "STORE ACTUAL LEVEL IN DTR0", kTwice},
    {0x22, 1, "SAVE PERSISTENT VARIABLES", kTwice},
    {0x23, 1, "SET OPERATING MODE", kTwice},
    {0x24, 1, "RESET MEMORY BANK", kTwice},
    {0x25, 1, "IDENTIFY DEVICE", kTwice},
    {0x2A, 1, "SET MAX LEVEL", kTwice},
    {0x2B, 1, "SET MIN LEVEL", kTwice},
    {0x2C, 1, "SET SYSTEM FAILURE LEVEL", kTwice},
    {0x2D, 1, "SET POWER ON LEVEL", kTwice},
    {0x2E, 1, "SET FADE TIME", kTwice},
    {0x2F, 1, "SET FADE RATE", kTwice},
    {0x30, 1, "SET EXTENDED FADE TIME", kTwice},
    {0x40, 16, "SET SCENE", kTwice},
    {0x50, 16, "REMOVE FROM SCENE", kTwice},
    {0x60, 16, "ADD TO GROUP", kTwice},
    {0x70, 16, "REMOVE FROM GROUP", kTwice},
    {0x80, 1, "SET SHORT ADDRESS", kTwice},
    {0x81, 1, "ENABLE WRITE MEMORY", kTwice},
    {0x90, 1, "QUERY STATUS", kOnce, R::status},
    {0x91, 1, "QUERY CONTROL GEAR PRESENT", kOnce, R::yesNo},
    {0x92, 1, "QUERY LAMP FAILURE", kOnce, R::yesNo},
    {0x93, 1, "QUERY LAMP POWER ON", kOnce, R::yesNo},
    {0x94, 1, "QUERY LIMIT ERROR", kOnce, R::yesNo},
    {0x95, 1, "QUERY RESET STATE", kOnce, R::yesNo},
    {0x96, 1, "QUERY MISSING SHORT ADDRESS", kOnce, R::yesNo},
    {0x97, 1, "QUERY VERSION NUMBER", kOnce, R::value},
    {0x98, 1, "QUERY CONTENT DTR0", kOnce, R::value},
    {0x99, 1, "QUERY DEVICE TYPE", kOnce, R::type},
    {0x9A, 1, "QUERY PHYSICAL MINIMUM", kOnce, R::level},
    {0x9B, 1, "QUERY POWER FAILURE", kOnce, R::yesNo},
    {0x9C, 1, "QUERY CONTENT DTR1", kOnce, R::value},
    {0x9D, 1, "QUERY CONTENT DTR2", kOnce, R::value},
    {0x9E, 1, "QUERY OPERATING MODE", kOnce, R::value},
    {0x9F, 1, "QUERY LIGHT SOURCE TYPE", kOnce, R::value},
    {0xA0, 1, "QUERY ACTUAL LEVEL", kOnce, R::level},
    {0xA1, 1, "QUERY MAX LEVEL", kOnce, R::level},
    {0xA2, 1, "QUERY MIN LEVEL", kOnce, R::level},
    {0xA3, 1, "QUERY POWER ON LEVEL", kOnce, R::level},
    {0xA4, 1, "QUERY SYSTEM FAILURE LEVEL", kOnce, R::level},
    {0xA5, 1, "QUERY FADE TIME FADE RATE", kOnce, R::value},
    {0xA6, 1, "QUERY MANUFACTURER SPECIFIC MODE", kOnce, R::value},
    {0xA7, 1, "QUERY NEXT DEVICE TYPE", kOnce, R::type},
    {0xA8, 1, "QUERY EXTENDED FADE TIME", kOnce, R::value},
    {0xAA, 1, "QUERY CONTROL GEAR FAILURE", kOnce, R::yesNo},
    {0xB0, 16, "QUERY SCENE LEVEL", kOnce, R::level},
    {0xC0, 1, "QUERY GROUPS 0-7", kOnce, R::value},
    {0xC1, 1, "QUERY GROUPS 8-15", kOnce, R::value},
    {0xC2, 1, "QUERY RANDOM ADDRESS H", kOnce, R::value},
    {0xC3, 1, "QUERY RANDOM ADDRESS M", kOnce, R::value},
    {0xC4, 1, "QUERY RANDOM ADDRESS L", kOnce, R::value},
    {0xC5, 1, "READ MEMORY LOCATION", kOnce, R::value},
    {0xFF, 1, "QUERY EXTENDED VERSION NUMBER", kOnce, R::value},
});

constexpr auto kLedModuleCommands = std::to_array<Command>({
    {0xE0, 1, "REFERENCE SYSTEM POWER", kTwice},
    {0xE1, 1, "ENABLE CURRENT PROTECTOR", kTwice},
    {0xE2, 1, "DISABLE CURRENT PROTECTOR", kTwice},
    {0xE3, 1, "SELECT DIMMING CURVE", kTwice},
    {0xE4, 1, "STORE DTR AS FAST FADE TIME", kTwice},
    {0xED, 1, "QUERY GEAR TYPE", kOnce, R::value},
    {0xEE, 1, "QUERY DIMMING CURVE", kOnce, R::value},
    {0xEF, 1, "QUERY POSSIBLE OPERATING MODE", kOnce, R::value},
    {0xF0, 1, "QUERY FEATURES", kOnce, R::value},
    {0xF1, 1, "QUERY FAILURE STATUS", kOnce, R::value},
    {0xF2, 1, "QUERY SHORT CIRCUIT", kOnce, R::yesNo},
    {0xF3, 1, "QUERY OPEN CIRCUIT", kOnce, R::yesNo},
    {0xF4, 1, "QUERY LOAD DECREASE", kOnce, R::yesNo},
    {0xF5, 1, "QUERY LOAD INCREASE", kOnce, R::yesNo},
    {0xF6, 1, "QUERY CURRENT PROTECTOR ACTIVE", kOnce, R::yesNo},
    {0xF7, 1, "QUERY THERMAL SHUTDOWN", kOnce, R::yesNo},
    {0xF8, 1, "QUERY THERMAL OVERLOAD", kOnce, R::yesNo},
    {0xF9, 1, "QUERY REFERENCE RUNNING", kOnce, R::yesNo},
    {0xFA, 1, "QUERY REFERENCE MEASUREMENT FAILED", kOnce, R::yesNo},
    {0xFB, 1, "QUERY CURRENT PROTECTOR ENABLED", kOnce, R::yesNo},
    {0xFC, 1, "QUERY OPERATING MODE", kOnce, R::value},
    {0xFD, 1, "QUERY FAST FADE TIME", kOnce, R::value},
    {0xFE, 1, "QUERY MIN FAST FADE TIME", kOnce, R::value},
});

constexpr auto kColorCommands = std::to_array<Command>({
    {0xE9, 1, "COLOUR TEMPERATURE TC STEP WARMER"},
    {0xEF, 1, "STORE COLOUR TEMPERATURE TC STEP INCREMENT", kTwice},
});

constexpr auto kSpecial = std::to_array<Special>({
    {0xA1, "TERMINATE"},
    {0xA3, "DTR0", Data::number},
    {0xA5, "INITIALISE", Data::whom, kTwice},
    {0xA7, "RANDOMISE", Data::none, kTwice},
    {0xA9, "COMPARE", Data::none, kOnce, R::yesNo},
    {0xAB, "WITHDRAW"},
    {0xAD, "PING"},
    {0xB1, "SEARCHADDRH", Data::hex},
    {0xB3, "SEARCHADDRM", Data::hex},
    {0xB5, "SEARCHADDRL", Data::hex},
    {0xB7, "PROGRAM SHORT ADDRESS", Data::address},
    {0xB9, "VERIFY SHORT ADDRESS", Data::address, kOnce, R::yesNo},
    {0xBB, "QUERY SHORT ADDRESS", Data::none, kOnce, R::shortAddress},
    {0xBD, "PHYSICAL SELECTION"},
    {0xC1, "ENABLE DEVICE TYPE", Data::number},
    {0xC3, "DTR1", Data::number},
    {0xC5, "DTR2", Data::number},
    {0xC7, "WRITE MEMORY LOCATION", Data::hex, kOnce, R::value},
    {0xC9, "WRITE MEMORY LOCATION NO REPLY", Data::hex},
});

constexpr auto kInstance = std::to_array<Command>({
    {0x61, 1, "SET EVENT PRIORITY", kTwice},
    {0x62, 1, "ENABLE INSTANCE", kTwice},
    {0x63, 1, "DISABLE INSTANCE", kTwice},
    {0x64, 1, "SET PRIMARY INSTANCE GROUP", kTwice},
    {0x65, 1, "SET INSTANCE GROUP 1", kTwice},
    {0x66, 1, "SET INSTANCE GROUP 2", kTwice},
    {0x67, 1, "SET EVENT SCHEME", kTwice},
    {0x68, 1, "SET EVENT FILTER", kTwice},
    {0x80, 1, "QUERY INSTANCE TYPE", kOnce, R::value},
    {0x81, 1, "QUERY RESOLUTION", kOnce, R::value},
    {0x82, 1, "QUERY INSTANCE ERROR", kOnce, R::value},
    {0x83, 1, "QUERY INSTANCE STATUS", kOnce, R::value},
    {0x84, 1, "QUERY EVENT PRIORITY", kOnce, R::value},
    {0x86, 1, "QUERY INSTANCE ENABLED", kOnce, R::yesNo},
    {0x88, 1, "QUERY PRIMARY INSTANCE GROUP", kOnce, R::value},
    {0x89, 1, "QUERY INSTANCE GROUP 1", kOnce, R::value},
    {0x8A, 1, "QUERY INSTANCE GROUP 2", kOnce, R::value},
    {0x8B, 1, "QUERY EVENT SCHEME", kOnce, R::value},
    {0x8C, 1, "QUERY INPUT VALUE", kOnce, R::value},
    {0x8D, 1, "QUERY INPUT VALUE LATCH", kOnce, R::value},
    {0x8E, 1, "QUERY FEATURE TYPE", kOnce, R::value},
    {0x8F, 1, "QUERY NEXT FEATURE TYPE", kOnce, R::value},
    {0x90, 1, "QUERY EVENT FILTER 0-7", kOnce, R::value},
    {0x91, 1, "QUERY EVENT FILTER 8-15", kOnce, R::value},
    {0x92, 1, "QUERY EVENT FILTER 16-23", kOnce, R::value},
});

std::string numbered(const Command& c, uint8_t code) {
  return c.count == 1 ? std::string(c.name) : std::format("{} {}", c.name, code - c.first);
}

const Command* commandOf(std::span<const Command> table, uint8_t code) {
  for (const Command& c : table) {
    if (code >= c.first && code < c.first + c.count) return &c;
  }
  return nullptr;
}

DaliSaid saidOf(const Command& c, uint32_t base, uint8_t code, std::string target) {
  return {.cls = base + code, .name = numbered(c, code), .text = std::move(target), .twice = c.twice, .reads = c.reads};
}

DaliSaid plain(DaliClass cls, std::string_view name, std::string text) {
  return {.cls = static_cast<uint32_t>(cls), .name = std::string(name), .text = std::move(text)};
}

std::string targetOf(uint8_t address) {
  if ((address & 0x80) == 0) return std::format("short address {}", address >> 1);
  if ((address & 0xE0) == 0x80) return std::format("group {}", (address >> 1) & 0x0F);
  if ((address & 0xFE) == 0xFE) return "broadcast";
  return "broadcast unaddressed";
}

bool isSpecial(uint8_t address) {
  const uint8_t top = address & 0xE0;
  return (address & 1) != 0 && (top == 0xA0 || top == 0xC0);
}

bool isReserved(uint8_t address) { return (address & 0x80) != 0 && (address & 0xE0) != 0x80 && (address & 0xFC) != 0xFC; }

std::string whomOf(uint8_t data) {
  if (data == 0x00) return "all";
  if (data == 0xFF) return "without short address";
  if ((data & 0x81) == 1) return std::format("short address {}", data >> 1);
  return std::format("0x{:02X}", data);
}

std::string dataText(Data kind, uint8_t data) {
  switch (kind) {
    case Data::none: return {};
    case Data::number: return std::format("{}", data);
    case Data::hex: return std::format("0x{:02X}", data);
    case Data::address:
      return (data & 0x81) == 1 ? std::format("short address {}", data >> 1) : std::format("0x{:02X}", data);
    case Data::whom: return whomOf(data);
  }
  return {};
}

DaliSaid specialCommand(uint8_t address, uint8_t data) {
  for (const Special& s : kSpecial) {
    if (s.address != address) continue;
    DaliSaid said{.cls = kSpecialCodes + address,
                  .name = std::string(s.name),
                  .text = dataText(s.data, data),
                  .twice = s.twice,
                  .reads = s.reads};
    if (address == 0xC1) said.enables = data;
    return said;
  }
  return plain(DaliClass::unknownCommand, "Unknown command", std::format("0x{:02X}, data 0x{:02X}", address, data));
}

DaliSaid extendedCommand(uint8_t code, const std::string& target, std::optional<uint8_t> type) {
  if (type == kLedModules) {
    if (const Command* c = commandOf(kLedModuleCommands, code)) return saidOf(*c, kLedCodes, code, target);
  }
  if (type == kColorControl) {
    if (const Command* c = commandOf(kColorCommands, code)) return saidOf(*c, kColorCodes, code, target);
  }
  return plain(DaliClass::extendedCommand, "Extended command", std::format("0x{:02X} to {}", code, target));
}

std::string deviceTarget(uint8_t address) {
  if ((address & 0x80) == 0) return std::format("short address {}", address >> 1);
  if ((address & 0xC0) == 0x80) return std::format("device group {}", (address >> 1) & 0x1F);
  if (address == 0xFF) return "broadcast";
  if (address == 0xFD) return "broadcast unaddressed";
  return std::format("address byte 0x{:02X}", address);
}

std::string instanceText(uint8_t instance) {
  if (instance <= 0x1F) return std::format(", instance {}", instance);
  return std::format(", instance byte 0x{:02X}", instance);
}

AnnotationRole roleOfReads(DaliReads reads) {
  return reads == DaliReads::nothing ? AnnotationRole::control : AnnotationRole::info;
}

plugin::AnnotationClass classOf(uint32_t id, std::string name, uint32_t row, AnnotationRole role,
                                ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
  return {.id = id, .name = std::move(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}};
}

void addCommands(std::vector<plugin::AnnotationClass>& classes, std::span<const Command> table, uint32_t base) {
  for (const Command& c : table) {
    for (uint8_t i = 0; i < c.count; ++i) {
      const auto code = static_cast<uint8_t>(c.first + i);
      classes.push_back(classOf(base + code, numbered(c, code), NativeDali::kRowCommands, roleOfReads(c.reads),
                                ValueFormat::text));
    }
  }
}

}

std::vector<plugin::AnnotationClass> daliClasses() {
  using C = DaliClass;
  using A = AnnotationRole;
  using F = ValueFormat;
  std::vector<plugin::AnnotationClass> classes;
  const auto add = [&classes](C cls, std::string_view name, uint32_t row, A role, F format = F::none,
                              uint32_t digits = 0) {
    classes.push_back(classOf(static_cast<uint32_t>(cls), std::string(name), row, role, format, digits));
  };
  constexpr uint32_t bits = NativeDali::kRowBits, fields = NativeDali::kRowFields, commands = NativeDali::kRowCommands,
                     answers = NativeDali::kRowAnswers, errors = NativeDali::kRowErrors;
  add(C::bit, "", bits, A::bit, F::decimal);
  add(C::start, "Start", fields, A::start);
  add(C::shortAddress, "Short address", fields, A::address, F::decimal);
  add(C::group, "Group", fields, A::address, F::decimal);
  add(C::broadcast, "Broadcast", fields, A::address);
  add(C::unaddressed, "Broadcast unaddressed", fields, A::address);
  add(C::specialAddress, "Special command", fields, A::control, F::hex, 2);
  add(C::addressByte, "Address byte", fields, A::address, F::hex, 2);
  add(C::level, "Level", fields, A::data, F::decimal);
  add(C::opcode, "Opcode", fields, A::control, F::hex, 2);
  add(C::data, "Data", fields, A::data, F::hex, 2);
  add(C::answerByte, "Value", fields, A::data, F::hex, 2);
  add(C::deviceGroup, "Device group", fields, A::address, F::decimal);
  add(C::instance, "Instance", fields, A::address, F::decimal);
  add(C::instanceByte, "Instance byte", fields, A::address, F::hex, 2);
  add(C::instanceType, "Instance type", fields, A::info, F::decimal);
  add(C::instanceGroup, "Instance group", fields, A::address, F::decimal);
  add(C::eventInfo, "Event info", fields, A::data, F::hex, 3);
  add(C::yes, "Yes", answers, A::ok);
  add(C::noAnswer, "No answer", answers, A::info);
  add(C::status, "Status", answers, A::data, F::text);
  add(C::answeredLevel, "Level", answers, A::data, F::decimal);
  add(C::deviceType, "Device type", answers, A::data, F::decimal);
  add(C::answeredShortAddress, "Short address", answers, A::address, F::decimal);
  add(C::value, "Value", answers, A::data, F::hex, 2);
  add(C::wrongCode, "Wrong Manchester code", errors, A::error);
  add(C::powerDown, "Bus power down", errors, A::error);
  add(C::tooLong, "Frame too long", errors, A::error);
  add(C::notTwice, "Not sent twice", errors, A::error, F::text);
  add(C::directLevel, "Level", commands, A::control, F::text);
  add(C::unknownCommand, "Unknown command", commands, A::info, F::text);
  add(C::extendedCommand, "Extended command", commands, A::info, F::text);
  add(C::deviceCommand, "Device command", commands, A::info, F::text);
  add(C::instanceCommand, "Instance command", commands, A::info, F::text);
  add(C::specialDeviceCommand, "Special device command", commands, A::info, F::text);
  add(C::event, "Event", commands, A::data, F::text);
  add(C::reservedEvent, "Reserved event", commands, A::info, F::text);
  add(C::otherFrame, "Other frame, bits", commands, A::info, F::decimal);
  addCommands(classes, kGear, kGearCodes);
  addCommands(classes, kLedModuleCommands, kLedCodes);
  addCommands(classes, kColorCommands, kColorCodes);
  addCommands(classes, kInstance, kInstanceCodes);
  for (const Special& s : kSpecial) {
    classes.push_back(classOf(kSpecialCodes + s.address, std::string(s.name), commands, roleOfReads(s.reads),
                              s.data == Data::none ? ValueFormat::none : ValueFormat::text));
  }
  return classes;
}

DaliSaid daliGearCommand(uint8_t address, uint8_t data, std::optional<uint8_t> enabledType) {
  if (isSpecial(address)) return specialCommand(address, data);
  if (isReserved(address)) {
    return plain(DaliClass::unknownCommand, "Unknown command", std::format("0x{:02X}, data 0x{:02X}", address, data));
  }
  const std::string target = targetOf(address);
  if ((address & 1) == 0) return plain(DaliClass::directLevel, "Level", std::format("{} to {}", data, target));
  if (data >= kFirstExtended && data <= kLastExtended) return extendedCommand(data, target, enabledType);
  if (const Command* c = commandOf(kGear, data)) return saidOf(*c, kGearCodes, data, target);
  return plain(DaliClass::unknownCommand, "Unknown command", std::format("0x{:02X} to {}", data, target));
}

DaliSaid daliDeviceCommand(uint8_t address, uint8_t instance, uint8_t opcode) {
  if (address == 0xC1) {
    return plain(DaliClass::specialDeviceCommand, "Special device command",
                 std::format("0x{:02X}, data 0x{:02X}", instance, opcode));
  }
  const std::string target = deviceTarget(address);
  if (instance == 0xFE) {
    return plain(DaliClass::deviceCommand, "Device command", std::format("0x{:02X} to {}", opcode, target));
  }
  if (const Command* c = commandOf(kInstance, opcode)) {
    return saidOf(*c, kInstanceCodes, opcode, target + instanceText(instance));
  }
  return plain(DaliClass::instanceCommand, "Instance command",
               std::format("0x{:02X} to {}{}", opcode, target, instanceText(instance)));
}

DaliSaid daliOtherFrame(uint64_t bits) {
  return {.cls = static_cast<uint32_t>(DaliClass::otherFrame), .number = bits};
}

}
