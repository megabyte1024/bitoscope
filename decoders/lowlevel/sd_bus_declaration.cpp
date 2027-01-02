/*
 * SPDX-License-Identifier: MIT
 */

#include <cstddef>
#include <format>
#include <string_view>
#include <utility>
#include <vector>

#include "native_sd_bus.h"
#include "sd_bus_tokens.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

DecoderDeclaration NativeSdBus::declaration() const {
  DecoderDeclaration d;
  d.name = "sd_bus";
  d.display = "SD card bus";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "clock", .display = "CLK"},
                {.name = "cmd", .description = "commands and responses", .display = "CMD"}};
  for (uint32_t i = 0; i < kDataLines; ++i) {
    d.channels.push_back({.name = std::format("d{}", i),
                          .description = std::format("data line {}", i),
                          .optional = true,
                          .display = std::format("DAT{}", i)});
  }
  d.options = {
      {.name = "bus_width",
       .description = "data lines of bus, auto: as command ACMD6 or start bits of block say",
       .defaultValue = "auto",
       .allowedValues = {{"auto", "Auto"}, "1", "4"},
       .display = "Bus width"},
      {.name = "block_bytes",
       .description = "length of data block that no command states",
       .type = OptionType::integer,
       .defaultValue = "512",
       .min = 1,
       .max = 2048,
       .display = "Block bytes"},
  };
  const auto add = [&d](uint32_t id, std::string_view name, AnnotationRole role, uint32_t row,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back({.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  add(kClassCommand, "", AnnotationRole::control, kRowCommands, ValueFormat::text);
  add(kClassIndex, "Index", AnnotationRole::address, kRowFields, ValueFormat::decimal);
  add(kClassArgument, "Argument", AnnotationRole::data, kRowFields, ValueFormat::hex, 8);
  add(kClassContent, "Content", AnnotationRole::data, kRowFields, ValueFormat::hex, 8);
  add(kClassRegisterContent, "Register", AnnotationRole::data, kRowFields, ValueFormat::bytes);
  add(kClassCrc7, "CRC7", AnnotationRole::control, kRowFields, ValueFormat::hex, 2);
  add(kClassBlock, "", AnnotationRole::data, kRowData, ValueFormat::text);
  add(kClassCrcStatus, "CRC status", AnnotationRole::ok, kRowData, ValueFormat::hex, 1);
  add(kClassWrongCrc7, "Wrong CRC7", AnnotationRole::error, kRowErrors);
  add(kClassWrongEndBit, "Wrong end bit", AnnotationRole::error, kRowErrors);
  add(kClassNoResponse, "No response", AnnotationRole::error, kRowErrors, ValueFormat::text);
  add(kClassBlockCut, "Block cut", AnnotationRole::error, kRowErrors);
  add(kClassNegativeCrcStatus, "Negative CRC status", AnnotationRole::error, kRowErrors);
  add(kClassWrongCrcStatus, "Wrong CRC status", AnnotationRole::error, kRowErrors, ValueFormat::hex, 1);
  add(kClassNoCrcStatus, "No CRC status", AnnotationRole::error, kRowErrors);
  constexpr std::array<std::string_view, kDataLines> kWrongCrc16{"Wrong CRC16 on DAT0", "Wrong CRC16 on DAT1", "Wrong CRC16 on DAT2",
                                                   "Wrong CRC16 on DAT3"};
  for (uint32_t i = 0; i < kDataLines; ++i) {
    add(kClassWrongCrc16 + i, kWrongCrc16[i], AnnotationRole::error, kRowErrors);
  }
  for (size_t kind = 1; kind < kSdResponseNames.size(); ++kind) {
    add(kClassResponse + static_cast<uint32_t>(kind), kSdResponseNames[kind], AnnotationRole::data, kRowResponses,
        ValueFormat::text);
  }
  const auto addCommand = [&d](uint32_t id, std::string_view prefix, const SdCommand& command) {
    d.classes.push_back({.id = id + command.index,
                         .name = std::format("{}{} {}", prefix, command.index, command.name),
                         .format = ValueFormat::hex,
                         .hexDigits = 8,
                         .role = AnnotationRole::control,
                         .rows = {kRowCommands}});
  };
  for (const SdCommand& command : sdCommands()) addCommand(kClassNamedCommand, "CMD", command);
  for (const SdCommand& command : sdApplicationCommands()) addCommand(kClassNamedApplicationCommand, "ACMD", command);
  d.rows = {{kRowFields, "Fields"},
            {kRowCommands, "Commands"},
            {kRowResponses, "Responses"},
            {kRowData, "Data"},
            {kRowErrors, "Errors"}};
  d.toldLateRows = {kRowFields};
  d.outputs = {{.name = "blocks",
                .description = "data blocks, value at begin is 1 for block written to card",
                .type = plugin::StreamType::packets,
                .width = 8,
                .display = "Blocks",
                .carries = "sd_bus"}};
  return d;
}

}
