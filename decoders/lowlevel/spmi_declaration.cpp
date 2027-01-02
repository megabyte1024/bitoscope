/*
 * SPDX-License-Identifier: MIT
 */

#include <array>
#include <string>
#include <string_view>

#include "native_spmi.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeSpmi::declaration() const {
  DecoderDeclaration d;
  d.name = "spmi";
  d.display = "SPMI";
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
  const auto addWithError = [&d](uint32_t id, std::string_view name, ValueFormat format, uint32_t digits) {
    d.classes.push_back({.id = id,
                         .name = std::string(name),
                         .format = format,
                         .hexDigits = digits,
                         .role = AnnotationRole::error,
                         .rows = {kRowFrames, kRowErrors}});
  };
  add(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal);
  add(kRowFrames, kClassAddress, "Address", AnnotationRole::address, ValueFormat::hex, 1);
  constexpr std::array<std::string_view, 17> kCommandNames{"Register 0 write",
                                                           "Register write",
                                                           "Register read",
                                                           "Extended register write",
                                                           "Extended register read",
                                                           "Extended register write long",
                                                           "Extended register read long",
                                                           "Reset",
                                                           "Sleep",
                                                           "Shutdown",
                                                           "Wakeup",
                                                           "Authenticate",
                                                           "Controller read",
                                                           "Controller write",
                                                           "Transfer bus ownership",
                                                           "Controller descriptor block read",
                                                           "Target descriptor block read"};
  static_assert(kClassRegisterZeroWrite + kCommandNames.size() == kClassByteCount);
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
  add(kRowFrames, kClassParity, "Parity bit", AnnotationRole::control, ValueFormat::decimal);
  add(kRowFrames, kClassBusPark, "Bus park", AnnotationRole::control);
  add(kRowFrames, kClassAck, "ACK", AnnotationRole::ok, ValueFormat::hex, 1);
  addWithError(kClassNack, "NACK", ValueFormat::hex, 1);
  add(kRowBus, kClassSequenceStart, "Sequence start", AnnotationRole::start);
  add(kRowBus, kClassAlertRequest, "Alert request", AnnotationRole::start, ValueFormat::hex, 1);
  add(kRowBus, kClassSecondaryRequest, "Secondary request", AnnotationRole::start, ValueFormat::hex, 1);
  add(kRowErrors, kClassWrongCommandParity, "Wrong parity of command", AnnotationRole::error, ValueFormat::hex, 3);
  add(kRowErrors, kClassWrongAddressParity, "Wrong parity of address", AnnotationRole::error, ValueFormat::hex, 2);
  add(kRowErrors, kClassWrongDataParity, "Wrong parity of data", AnnotationRole::error, ValueFormat::hex, 2);
  add(kRowErrors, kClassNoResponse, "No response", AnnotationRole::error, ValueFormat::hex, 1);
  add(kRowErrors, kClassSequenceCut, "Sequence cut", AnnotationRole::error);
  addWithError(kClassUnknownCommand, "Unknown command", ValueFormat::hex, 2);
  add(kRowErrors, kClassWrongBusPark, "Wrong bus park", AnnotationRole::error);
  d.rows = {{kRowBits, "Bits"}, {kRowFrames, "Frames"}, {kRowOperations, "Operations"}, {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  return d;
}

}
