/*
 * SPDX-License-Identifier: MIT
 */

#include <string>
#include <string_view>

#include "i3c_commands.h"
#include "native_i3c.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeI3c::declaration() const {
  DecoderDeclaration d;
  d.name = "i3c";
  d.display = "I3C";
  d.version = "0.6.0";
  d.channels = {{.name = "scl", .description = "clock", .display = "SCL"},
                {.name = "sda", .description = "data", .display = "SDA"}};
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
  add(kRowBytes, kClassAddressWrite, "Address write", AnnotationRole::address, ValueFormat::address7);
  add(kRowBytes, kClassAddressRead, "Address read", AnnotationRole::address, ValueFormat::address7);
  add(kRowBytes, kClassAck, "ACK", AnnotationRole::ok);
  add(kRowBytes, kClassNack, "NACK", AnnotationRole::error);
  add(kRowBytes, kClassDataWrite, "Data write", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassDataRead, "Data read", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassParityBit, "Parity bit", AnnotationRole::control, ValueFormat::decimal);
  add(kRowBytes, kClassMoreData, "More data", AnnotationRole::control);
  add(kRowBytes, kClassEndOfData, "End of data", AnnotationRole::control);
  add(kRowBytes, kClassNinthBit, "9th bit", AnnotationRole::control, ValueFormat::decimal);
  add(kRowBytes, kClassCommand, "Command", AnnotationRole::info, ValueFormat::hex, 2);
  add(kRowBytes, kClassVendorCommand, "Vendor command", AnnotationRole::info, ValueFormat::hex, 2);
  add(kRowBytes, kClassDefiningByte, "Defining byte", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassProvisionedId, "Provisioned ID", AnnotationRole::data, ValueFormat::hex, 12);
  add(kRowBytes, kClassBcr, "BCR", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassDcr, "DCR", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassDynamicAddress, "Dynamic address", AnnotationRole::address, ValueFormat::address7);
  add(kRowOperations, kClassOperation, "", AnnotationRole::control, ValueFormat::text);
  add(kRowBus, kClassStart, "Start", AnnotationRole::start);
  add(kRowBus, kClassStartRepeat, "Start repeat", AnnotationRole::start);
  add(kRowBus, kClassStop, "Stop", AnnotationRole::stop);
  add(kRowBus, kClassInterrupt, "In-band interrupt", AnnotationRole::info, ValueFormat::address7);
  add(kRowBus, kClassInterruptOrRead, "In-band interrupt or read", AnnotationRole::info, ValueFormat::address7);
  add(kRowBus, kClassHotJoin, "Hot-join request", AnnotationRole::info);
  add(kRowBus, kClassRoleRequest, "Controller role request or empty write", AnnotationRole::info,
      ValueFormat::address7);
  add(kRowBus, kClassHdrEntry, "HDR entry", AnnotationRole::control, ValueFormat::decimal);
  add(kRowBus, kClassHdrRestart, "HDR restart", AnnotationRole::control);
  add(kRowBus, kClassHdrExit, "HDR exit", AnnotationRole::control);
  add(kRowBus, kClassTargetReset, "Target reset", AnnotationRole::control);
  add(kRowErrors, kClassWrongParity, "Wrong parity", AnnotationRole::error, ValueFormat::hex, 2);
  add(kRowErrors, kClassNoAck, "No ACK", AnnotationRole::error, ValueFormat::address7);
  add(kRowErrors, kClassCut, "Transfer cut", AnnotationRole::error);
  add(kRowErrors, kClassUnknownCommand, "Unknown command", AnnotationRole::error, ValueFormat::hex, 2);
  for (const I3cCommand& command : i3cCommands()) {
    add(kRowBytes, kClassNamedCommand + command.code, command.name, AnnotationRole::control, ValueFormat::hex, 2);
  }
  d.rows = {{kRowBits, "Bits"}, {kRowBytes, "Bytes"}, {kRowOperations, "Operations"}, {kRowBus, "Bus"},
            {kRowErrors, "Errors"}};
  return d;
}

}
