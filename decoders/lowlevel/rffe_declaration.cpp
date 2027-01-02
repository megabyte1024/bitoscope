/*
 * SPDX-License-Identifier: MIT
 */

#include <array>
#include <string>
#include <string_view>

#include "native_rffe.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeRffe::declaration() const {
  DecoderDeclaration d;
  d.name = "rffe";
  d.display = "RFFE";
  d.version = "0.6.0";
  d.channels = {{.name = "sclk", .description = "clock", .display = "SCLK"},
                {.name = "sdata", .description = "data", .display = "SDATA"}};
  d.options = {{.name = "show_bits",
                .description = "show every bit",
                .defaultValue = "yes",
                .allowedValues = {"yes", "no"},
                .display = "Show bits"}};
  const auto add = [&d](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back(
        {.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  add(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal);
  add(kRowFrames, kClassTarget, "Target", AnnotationRole::address, ValueFormat::hex, 1);
  add(kRowFrames, kClassBroadcast, "Broadcast", AnnotationRole::address);
  constexpr std::array<std::string_view, 8> kCommandNames{"Register 0 write",
                                                          "Register write",
                                                          "Register read",
                                                          "Extended register write",
                                                          "Extended register read",
                                                          "Extended register write long",
                                                          "Extended register read long",
                                                          "Masked write"};
  for (uint32_t i = 0; i < kCommandNames.size(); ++i) {
    add(kRowFrames, kClassRegisterZeroWrite + i, kCommandNames[i], AnnotationRole::control);
    add(kRowOperations, operationOf(kClassRegisterZeroWrite + i), kCommandNames[i], AnnotationRole::data,
        ValueFormat::text);
  }
  add(kRowFrames, kClassByteCount, "Byte count", AnnotationRole::control, ValueFormat::decimal);
  add(kRowFrames, kClassRegister, "Register", AnnotationRole::address, ValueFormat::hex, 2);
  add(kRowFrames, kClassRegisterHigh, "Register high", AnnotationRole::address, ValueFormat::hex, 2);
  add(kRowFrames, kClassRegisterLow, "Register low", AnnotationRole::address, ValueFormat::hex, 2);
  add(kRowFrames, kClassData, "Data", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowFrames, kClassReadData, "Read data", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowFrames, kClassMask, "Mask", AnnotationRole::control, ValueFormat::hex, 2);
  add(kRowFrames, kClassParity, "Parity bit", AnnotationRole::control, ValueFormat::decimal);
  add(kRowFrames, kClassBusPark, "Bus park", AnnotationRole::control);
  add(kRowBus, kClassSequenceStart, "Sequence start", AnnotationRole::start);
  add(kRowErrors, kClassWrongCommandParity, "Wrong parity of command", AnnotationRole::error, ValueFormat::hex, 3);
  add(kRowErrors, kClassWrongAddressParity, "Wrong parity of address", AnnotationRole::error, ValueFormat::hex, 2);
  add(kRowErrors, kClassWrongDataParity, "Wrong parity of data", AnnotationRole::error, ValueFormat::hex, 2);
  add(kRowErrors, kClassNoResponse, "No response", AnnotationRole::error, ValueFormat::hex, 1);
  add(kRowErrors, kClassSequenceCut, "Sequence cut", AnnotationRole::error);
  d.classes.push_back({.id = kClassUnknownCommand,
                       .name = "Unknown command",
                       .format = ValueFormat::hex,
                       .hexDigits = 2,
                       .role = AnnotationRole::error,
                       .rows = {kRowFrames, kRowErrors}});
  add(kRowErrors, kClassWrongBusPark, "Wrong bus park", AnnotationRole::error);
  d.rows = {{kRowBits, "Bits"}, {kRowFrames, "Frames"}, {kRowOperations, "Operations"}, {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  return d;
}

}
