/*
 * SPDX-License-Identifier: MIT
 */

#include "cec_commands.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

#include "native_cec.h"

namespace bitoscope::decoders_lowlevel {

namespace {

using plugin::AnnotationRole;
using plugin::ValueFormat;

struct Name {
  uint8_t code;
  std::string_view words;
};

constexpr auto kAddresses = std::to_array<std::string_view>(
    {"TV", "Recording 1", "Recording 2", "Tuner 1", "Playback 1", "Audio system", "Tuner 2", "Tuner 3", "Playback 2",
     "Recording 3", "Tuner 4", "Playback 3", "Reserved", "Reserved", "Specific use"});
constexpr uint8_t kBroadcast = 15;

constexpr auto kDeviceTypes = std::to_array<Name>({{0, "TV"}, {1, "Recording"}, {3, "Tuner"}, {4, "Playback"},
                                                   {5, "Audio system"}, {6, "Switch"}, {7, "Processor"}});
constexpr auto kPowerStatus = std::to_array<Name>(
    {{0, "On"}, {1, "Standby"}, {2, "Standby to On"}, {3, "On to Standby"}});
constexpr auto kVersions = std::to_array<Name>(
    {{0, "1.1"}, {1, "1.2"}, {2, "1.2a"}, {3, "1.3"}, {4, "1.3a"}, {5, "1.4"}, {6, "2.0"}});
constexpr auto kAbortReasons = std::to_array<Name>({{0, "Unrecognized opcode"},
                                                    {1, "Not in correct mode to respond"},
                                                    {2, "Cannot provide source"},
                                                    {3, "Invalid operand"},
                                                    {4, "Refused"},
                                                    {5, "Unable to determine"}});
constexpr auto kOnOff = std::to_array<Name>({{0, "Off"}, {1, "On"}});
constexpr auto kDeckInfo = std::to_array<Name>(
    {{0x11, "Play"}, {0x12, "Record"}, {0x13, "Play reverse"}, {0x14, "Still"}, {0x15, "Slow"}, {0x16, "Slow reverse"},
     {0x17, "Fast forward"}, {0x18, "Fast reverse"}, {0x19, "No media"}, {0x1A, "Stop"}, {0x1B, "Skip forward"},
     {0x1C, "Skip reverse"}, {0x1D, "Index search forward"}, {0x1E, "Index search reverse"}, {0x1F, "Other status"}});
constexpr auto kPlayModes = std::to_array<Name>(
    {{0x05, "Fast forward, minimum speed"}, {0x06, "Fast forward, medium speed"},
     {0x07, "Fast forward, maximum speed"}, {0x09, "Fast reverse, minimum speed"},
     {0x0A, "Fast reverse, medium speed"}, {0x0B, "Fast reverse, maximum speed"},
     {0x15, "Slow forward, minimum speed"}, {0x16, "Slow forward, medium speed"},
     {0x17, "Slow forward, maximum speed"}, {0x19, "Slow reverse, minimum speed"},
     {0x1A, "Slow reverse, medium speed"}, {0x1B, "Slow reverse, maximum speed"}, {0x20, "Play reverse"},
     {0x24, "Play forward"}, {0x25, "Play still"}});
constexpr auto kDeckControl = std::to_array<Name>(
    {{1, "Skip forward or wind"}, {2, "Skip reverse or rewind"}, {3, "Stop"}, {4, "Eject"}});
constexpr auto kStatusRequest = std::to_array<Name>({{1, "On"}, {2, "Off"}, {3, "Once"}});
constexpr auto kMenuRequest = std::to_array<Name>({{0, "Activate"}, {1, "Deactivate"}, {2, "Query"}});
constexpr auto kMenuState = std::to_array<Name>({{0, "Activated"}, {1, "Deactivated"}});
constexpr auto kDisplayControl = std::to_array<Name>(
    {{0x00, "for default time"}, {0x40, "until cleared"}, {0x80, "clear previous message"}});
constexpr auto kAudioRate = std::to_array<Name>(
    {{0, "Off"}, {1, "Standard rate, wide range"}, {2, "Fast rate, wide range"}, {3, "Slow rate, wide range"},
     {4, "Standard rate, narrow range"}, {5, "Fast rate, narrow range"}, {6, "Slow rate, narrow range"}});
constexpr auto kKeys = std::to_array<Name>(
    {{0x00, "Select"}, {0x01, "Up"}, {0x02, "Down"}, {0x03, "Left"}, {0x04, "Right"}, {0x05, "Right-Up"},
     {0x06, "Right-Down"}, {0x07, "Left-Up"}, {0x08, "Left-Down"}, {0x09, "Root Menu"}, {0x0A, "Setup Menu"},
     {0x0B, "Contents Menu"}, {0x0C, "Favorite Menu"}, {0x0D, "Exit"}, {0x10, "Media Top Menu"},
     {0x11, "Media Context-Sensitive Menu"}, {0x1D, "Number Entry Mode"}, {0x1E, "11"}, {0x1F, "12"}, {0x20, "0"}, {0x21, "1"}, {0x22, "2"},
     {0x23, "3"}, {0x24, "4"}, {0x25, "5"}, {0x26, "6"}, {0x27, "7"}, {0x28, "8"}, {0x29, "9"}, {0x2A, "Dot"},
     {0x2B, "Enter"}, {0x2C, "Clear"}, {0x2F, "Next Favorite"}, {0x30, "Channel Up"}, {0x31, "Channel Down"},
     {0x32, "Previous Channel"}, {0x33, "Sound Select"}, {0x34, "Input Select"}, {0x35, "Display Information"},
     {0x36, "Help"}, {0x37, "Page Up"}, {0x38, "Page Down"}, {0x40, "Power"}, {0x41, "Volume Up"},
     {0x42, "Volume Down"}, {0x43, "Mute"}, {0x44, "Play"}, {0x45, "Stop"}, {0x46, "Pause"}, {0x47, "Record"},
     {0x48, "Rewind"}, {0x49, "Fast Forward"}, {0x4A, "Eject"}, {0x4B, "Forward"}, {0x4C, "Backward"},
     {0x4D, "Stop-Record"}, {0x4E, "Pause-Record"}, {0x50, "Angle"}, {0x51, "Sub picture"}, {0x52, "Video on Demand"},
     {0x53, "Electronic Program Guide"}, {0x54, "Timer Programming"}, {0x55, "Initial Configuration"}, {0x56, "Select Broadcast Type"},
     {0x57, "Select Sound Presentation"}, {0x58, "Audio Description"}, {0x59, "Internet"}, {0x5A, "3D Mode"}, {0x60, "Play Function"},
     {0x61, "Pause-Play Function"}, {0x62, "Record Function"}, {0x63, "Pause-Record Function"},
     {0x64, "Stop Function"}, {0x65, "Mute Function"}, {0x66, "Restore Volume Function"}, {0x67, "Tune Function"},
     {0x68, "Select Media Function"}, {0x69, "Select A/V Input Function"}, {0x6A, "Select Audio Input Function"},
     {0x6B, "Power Toggle Function"}, {0x6C, "Power Off Function"}, {0x6D, "Power On Function"}, {0x71, "F1 Blue"},
     {0x72, "F2 Red"}, {0x73, "F3 Green"}, {0x74, "F4 Yellow"}, {0x75, "F5"}, {0x76, "Data"}});

enum class Field : uint8_t {
  none,
  physical,
  original,
  replacement,
  vendor,
  deviceType,
  key,
  power,
  version,
  audioStatus,
  featureOpcode,
  abortReason,
  audioMode,
  deckInfo,
  playMode,
  deckControl,
  statusRequest,
  menuRequest,
  menuState,
  displayControl,
  audioRate,
  language,
  text,
};

struct FieldShape {
  CecClass cls = CecClass::operand;
  uint8_t width = 1;
  std::span<const Name> names{};
};

FieldShape shapeOf(Field field) {
  using C = CecClass;
  switch (field) {
    case Field::physical: return {C::physicalAddress, 2};
    case Field::original: return {C::originalAddress, 2};
    case Field::replacement: return {C::newAddress, 2};
    case Field::vendor: return {C::vendorId, 3};
    case Field::deviceType: return {C::deviceType, 1, kDeviceTypes};
    case Field::key: return {C::key, 1, kKeys};
    case Field::power: return {C::powerStatus, 1, kPowerStatus};
    case Field::version: return {C::cecVersion, 1, kVersions};
    case Field::audioStatus: return {C::audioStatus, 1};
    case Field::featureOpcode: return {C::featureOpcode, 1};
    case Field::abortReason: return {C::abortReason, 1, kAbortReasons};
    case Field::audioMode: return {C::audioMode, 1, kOnOff};
    case Field::deckInfo: return {C::deckInfo, 1, kDeckInfo};
    case Field::playMode: return {C::playMode, 1, kPlayModes};
    case Field::deckControl: return {C::deckControlMode, 1, kDeckControl};
    case Field::statusRequest: return {C::statusRequest, 1, kStatusRequest};
    case Field::menuRequest: return {C::menuRequest, 1, kMenuRequest};
    case Field::menuState: return {C::menuState, 1, kMenuState};
    case Field::displayControl: return {C::displayControl, 1, kDisplayControl};
    case Field::audioRate: return {C::audioRate, 1, kAudioRate};
    case Field::language: return {C::operand, 3};
    default: return {};
  }
}

struct Opcode {
  uint8_t code;
  std::string_view name;
  std::array<Field, 2> fields{};
};

constexpr auto kOpcodes = std::to_array<Opcode>({
    {0x00, "Feature Abort", {Field::featureOpcode, Field::abortReason}},
    {0x04, "Image View On"},
    {0x05, "Tuner Step Increment"},
    {0x06, "Tuner Step Decrement"},
    {0x07, "Tuner Device Status"},
    {0x08, "Give Tuner Device Status", {Field::statusRequest}},
    {0x09, "Record On"},
    {0x0A, "Record Status"},
    {0x0B, "Record Off"},
    {0x0D, "Text View On"},
    {0x0F, "Record TV Screen"},
    {0x1A, "Give Deck Status", {Field::statusRequest}},
    {0x1B, "Deck Status", {Field::deckInfo}},
    {0x32, "Set Menu Language", {Field::language}},
    {0x33, "Clear Analogue Timer"},
    {0x34, "Set Analogue Timer"},
    {0x35, "Timer Status"},
    {0x36, "Standby"},
    {0x41, "Play", {Field::playMode}},
    {0x42, "Deck Control", {Field::deckControl}},
    {0x43, "Timer Cleared Status"},
    {0x44, "User Control Pressed", {Field::key}},
    {0x45, "User Control Released"},
    {0x46, "Give OSD Name"},
    {0x47, "Set OSD Name", {Field::text}},
    {0x50, "Request LIP Support"},
    {0x51, "Report LIP Support"},
    {0x52, "Request Audio and Video Latency"},
    {0x53, "Report Audio and Video Latency"},
    {0x54, "Request Audio Latency"},
    {0x55, "Report Audio Latency"},
    {0x56, "Request Video Latency"},
    {0x57, "Report Video Latency"},
    {0x58, "Update SQID"},
    {0x64, "Set OSD String", {Field::displayControl, Field::text}},
    {0x67, "Set Timer Program Title", {Field::text}},
    {0x70, "System Audio Mode Request", {Field::physical}},
    {0x71, "Give Audio Status"},
    {0x72, "Set System Audio Mode", {Field::audioMode}},
    {0x73, "Set Audio Volume Level"},
    {0x7A, "Report Audio Status", {Field::audioStatus}},
    {0x7D, "Give System Audio Mode Status"},
    {0x7E, "System Audio Mode Status", {Field::audioMode}},
    {0x80, "Routing Change", {Field::original, Field::replacement}},
    {0x81, "Routing Information", {Field::physical}},
    {0x82, "Active Source", {Field::physical}},
    {0x83, "Give Physical Address"},
    {0x84, "Report Physical Address", {Field::physical, Field::deviceType}},
    {0x85, "Request Active Source"},
    {0x86, "Set Stream Path", {Field::physical}},
    {0x87, "Device Vendor ID", {Field::vendor}},
    {0x89, "Vendor Command"},
    {0x8A, "Vendor Remote Button Down"},
    {0x8B, "Vendor Remote Button Up"},
    {0x8C, "Give Device Vendor ID"},
    {0x8D, "Menu Request", {Field::menuRequest}},
    {0x8E, "Menu Status", {Field::menuState}},
    {0x8F, "Give Device Power Status"},
    {0x90, "Report Power Status", {Field::power}},
    {0x91, "Get Menu Language"},
    {0x92, "Select Analogue Service"},
    {0x93, "Select Digital Service"},
    {0x97, "Set Digital Timer"},
    {0x99, "Clear Digital Timer"},
    {0x9A, "Set Audio Rate", {Field::audioRate}},
    {0x9D, "Inactive Source", {Field::physical}},
    {0x9E, "CEC Version", {Field::version}},
    {0x9F, "Get CEC Version"},
    {0xA0, "Vendor Command With ID", {Field::vendor}},
    {0xA1, "Clear External Timer"},
    {0xA2, "Set External Timer"},
    {0xA3, "Report Short Audio Descriptor"},
    {0xA4, "Request Short Audio Descriptor"},
    {0xA5, "Give Features"},
    {0xA6, "Report Features"},
    {0xA7, "Request Current Latency"},
    {0xA8, "Report Current Latency"},
    {0xC0, "Initiate ARC"},
    {0xC1, "Report ARC Initiated"},
    {0xC2, "Report ARC Terminated"},
    {0xC3, "Request ARC Initiation"},
    {0xC4, "Request ARC Termination"},
    {0xC5, "Terminate ARC"},
    {0xF8, "CDC Message"},
    {0xFF, "Abort"},
});

const Opcode* opcodeOf(uint8_t code) {
  const auto found = std::ranges::find(kOpcodes, code, &Opcode::code);
  return found == kOpcodes.end() ? nullptr : &*found;
}

std::string hexBytes(std::span<const uint8_t> bytes) {
  std::string text;
  for (const uint8_t byte : bytes) text += std::format("{}0x{:02X}", text.empty() ? "" : " ", byte);
  return text;
}

std::string_view textOfBytes(std::span<const uint8_t> bytes) {
  return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

uint32_t numberOf(std::span<const uint8_t> bytes) {
  uint32_t value = 0;
  for (const uint8_t byte : bytes) value = value << 8 | byte;
  return value;
}

std::string wordsOf(Field field, std::span<const uint8_t> bytes) {
  const uint32_t value = numberOf(bytes);
  switch (field) {
    case Field::physical:
    case Field::original:
    case Field::replacement:
      return std::format("{}.{}.{}.{}", value >> 12, value >> 8 & 0xF, value >> 4 & 0xF, value & 0xF);
    case Field::vendor: return std::format("0x{:06X}", value);
    case Field::featureOpcode: {
      const Opcode* opcode = opcodeOf(static_cast<uint8_t>(value));
      return opcode != nullptr ? std::string(opcode->name) : hexBytes(bytes);
    }
    case Field::audioStatus: {
      const uint32_t volume = value & 0x7F;
      const std::string_view mute = (value & 0x80) != 0 ? "on" : "off";
      if (volume == 0x7F) return std::format("volume unknown, mute {}", mute);
      if (volume > 100) return std::format("volume reserved, mute {}", mute);
      return std::format("volume {}, mute {}", volume, mute);
    }
    case Field::language:
    case Field::text: return std::string(textOfBytes(bytes));
    default: {
      const auto names = shapeOf(field).names;
      const auto found = std::ranges::find(names, static_cast<uint8_t>(value), &Name::code);
      return found != names.end() ? std::string(found->words) : hexBytes(bytes);
    }
  }
}

std::string operandWords(const Opcode& opcode, std::span<const uint8_t> operands) {
  std::string text;
  const auto add = [&text](std::string_view words) { text += std::format(", {}", words); };
  for (const Field field : opcode.fields) {
    if (field == Field::none || operands.empty()) break;
    const size_t width = field == Field::text ? operands.size() : shapeOf(field).width;
    if (width > operands.size()) break;
    add(wordsOf(field, operands.first(width)));
    operands = operands.subspan(width);
  }
  if (!operands.empty()) add(hexBytes(operands));
  return text;
}

plugin::AnnotationClass classOf(uint32_t id, std::string_view name, uint32_t row, AnnotationRole role,
                                ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
  return {.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}};
}

}

std::string cecHeaderText(uint8_t header) {
  const uint8_t from = header >> 4;
  const uint8_t to = header & 0x0F;
  return std::format("{} to {}", from == kBroadcast ? "Unregistered" : kAddresses[from],
                     to == kBroadcast ? "all" : kAddresses[to]);
}

CecValue cecOperandValue(std::span<const uint8_t> message) {
  const Opcode* opcode = opcodeOf(message[1]);
  const std::span<const uint8_t> operands = message.subspan(2);
  size_t end = 0;
  for (const Field field : opcode != nullptr ? opcode->fields : std::array<Field, 2>{}) {
    if (field == Field::none || field == Field::text) break;
    const FieldShape shape = shapeOf(field);
    end += shape.width;
    if (end == operands.size() && shape.cls != CecClass::operand) {
      return {static_cast<uint32_t>(shape.cls), numberOf(operands.last(shape.width))};
    }
    if (end >= operands.size()) break;
  }
  return {static_cast<uint32_t>(CecClass::operand), operands.back()};
}

CecMessage cecMessage(std::span<const uint8_t> message) {
  std::string text = cecHeaderText(message[0]);
  if (message.size() == 1) return {static_cast<uint32_t>(CecClass::pollingMessage), text};
  const Opcode* opcode = opcodeOf(message[1]);
  if (opcode == nullptr) {
    text += std::format(", opcode {}", hexBytes(message.subspan(1, 1)));
    if (message.size() > 2) text += std::format(", {}", hexBytes(message.subspan(2)));
    return {static_cast<uint32_t>(CecClass::unknownMessage), text};
  }
  text += operandWords(*opcode, message.subspan(2));
  return {kCecOpcodeClasses + opcode->code, text};
}

std::vector<plugin::AnnotationClass> cecClasses() {
  using C = CecClass;
  using A = AnnotationRole;
  using F = ValueFormat;
  constexpr uint32_t bits = NativeCec::kRowBits, blocks = NativeCec::kRowBlocks, messages = NativeCec::kRowMessages,
                     errors = NativeCec::kRowErrors;
  std::vector<plugin::AnnotationClass> classes;
  const auto add = [&classes](C cls, std::string_view name, uint32_t row, A role, F format = F::none,
                              uint32_t digits = 0) {
    classes.push_back(classOf(static_cast<uint32_t>(cls), name, row, role, format, digits));
  };
  add(C::bit, "", bits, A::bit, F::decimal);
  add(C::start, "Start", bits, A::start);
  add(C::header, "Header", blocks, A::address, F::text);
  add(C::opcode, "Opcode", blocks, A::control, F::hex, 2);
  add(C::operand, "Operand", blocks, A::data, F::hex, 2);
  add(C::eom, "EOM", blocks, A::control, F::decimal);
  add(C::ack, "ACK", blocks, A::ok);
  add(C::noAck, "No ACK", blocks, A::error);
  add(C::refused, "Refused", blocks, A::error);
  add(C::notRefused, "Not refused", blocks, A::ok);
  add(C::physicalAddress, "Physical address", blocks, A::address, F::hex, 4);
  add(C::originalAddress, "Original address", blocks, A::address, F::hex, 4);
  add(C::newAddress, "New address", blocks, A::address, F::hex, 4);
  add(C::vendorId, "Vendor ID", blocks, A::info, F::hex, 6);
  add(C::deviceType, "Device type", blocks, A::info, F::decimal);
  add(C::key, "Key", blocks, A::data, F::hex, 2);
  add(C::powerStatus, "Power status", blocks, A::data, F::decimal);
  add(C::cecVersion, "CEC version", blocks, A::info, F::decimal);
  add(C::audioStatus, "Audio status", blocks, A::data, F::hex, 2);
  add(C::featureOpcode, "Aborted opcode", blocks, A::control, F::hex, 2);
  add(C::abortReason, "Abort reason", blocks, A::data, F::decimal);
  add(C::audioMode, "System audio mode", blocks, A::data, F::decimal);
  add(C::deckInfo, "Deck information", blocks, A::data, F::hex, 2);
  add(C::playMode, "Play mode", blocks, A::data, F::hex, 2);
  add(C::deckControlMode, "Deck control mode", blocks, A::data, F::decimal);
  add(C::statusRequest, "Status request", blocks, A::data, F::decimal);
  add(C::menuRequest, "Menu request", blocks, A::data, F::decimal);
  add(C::menuState, "Menu state", blocks, A::data, F::decimal);
  add(C::displayControl, "Display control", blocks, A::data, F::hex, 2);
  add(C::audioRate, "Audio rate", blocks, A::data, F::decimal);
  add(C::pollingMessage, "Polling message", messages, A::info, F::text);
  add(C::unknownMessage, "Unknown message", messages, A::info, F::text);
  add(C::notAcknowledged, "Not acknowledged", errors, A::error);
  add(C::refusedBroadcast, "Refused broadcast", errors, A::error);
  add(C::wrongBitTime, "Wrong bit time", errors, A::error);
  add(C::errorNotification, "Error notification", errors, A::error);
  add(C::messageCut, "Message cut", errors, A::error);
  add(C::messageTooLong, "Message too long", errors, A::error);
  for (const Opcode& opcode : kOpcodes) {
    classes.push_back(classOf(kCecOpcodeClasses + opcode.code, opcode.name, messages, A::control, F::text));
  }
  return classes;
}

}
