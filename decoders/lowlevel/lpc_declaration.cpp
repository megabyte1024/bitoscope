/*
 * SPDX-License-Identifier: MIT
 */

#include <array>
#include <string>
#include <string_view>

#include "native_lpc.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

namespace {

struct Kind {
  uint32_t cls;
  std::string_view name;
  AnnotationRole role;
  ValueFormat format = ValueFormat::none;
  uint32_t digits = 0;
};

constexpr auto kDecimal = ValueFormat::decimal;
constexpr auto kHex = ValueFormat::hex;

constexpr std::array<Kind, 28> kFieldKinds{{
    {NativeLpc::kClassStart, "Start", AnnotationRole::start},
    {NativeLpc::kClassGrantZero, "Bus master 0 grant", AnnotationRole::start},
    {NativeLpc::kClassGrantOne, "Bus master 1 grant", AnnotationRole::start},
    {NativeLpc::kClassTpmStart, "TPM start", AnnotationRole::start},
    {NativeLpc::kClassFirmwareReadStart, "Firmware read start", AnnotationRole::start},
    {NativeLpc::kClassFirmwareWriteStart, "Firmware write start", AnnotationRole::start},
    {NativeLpc::kClassStop, "Stop", AnnotationRole::control},
    {NativeLpc::kClassIoReadType, "I/O read", AnnotationRole::control},
    {NativeLpc::kClassIoWriteType, "I/O write", AnnotationRole::control},
    {NativeLpc::kClassMemoryReadType, "Memory read", AnnotationRole::control},
    {NativeLpc::kClassMemoryWriteType, "Memory write", AnnotationRole::control},
    {NativeLpc::kClassDmaReadType, "DMA read", AnnotationRole::control},
    {NativeLpc::kClassDmaWriteType, "DMA write", AnnotationRole::control},
    {NativeLpc::kClassIdsel, "IDSEL", AnnotationRole::address, kHex, 1},
    {NativeLpc::kClassAddress16, "Address", AnnotationRole::address, kHex, 4},
    {NativeLpc::kClassAddress28, "Address", AnnotationRole::address, kHex, 7},
    {NativeLpc::kClassAddress32, "Address", AnnotationRole::address, kHex, 8},
    {NativeLpc::kClassSize, "Size", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassChannel, "Channel", AnnotationRole::address, kDecimal},
    {NativeLpc::kClassLastChannel, "Channel with terminal count", AnnotationRole::address, kDecimal},
    {NativeLpc::kClassTar, "TAR", AnnotationRole::control},
    {NativeLpc::kClassReady, "SYNC ready, waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassReadyLong, "SYNC ready, long waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassReadyMore, "SYNC ready more, waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassReadyMoreLong, "SYNC ready more, long waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassErrorSync, "SYNC error, waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassErrorSyncLong, "SYNC error, long waits", AnnotationRole::control, kDecimal},
    {NativeLpc::kClassData, "Data", AnnotationRole::data, kHex, 2},
}};

constexpr std::array<std::string_view, 14> kCycleNames{"I/O read",
                                                       "I/O write",
                                                       "Memory read",
                                                       "Memory write",
                                                       "DMA read",
                                                       "DMA write",
                                                       "Firmware memory read",
                                                       "Firmware memory write",
                                                       "TPM read",
                                                       "TPM write",
                                                       "Bus master I/O read",
                                                       "Bus master I/O write",
                                                       "Bus master memory read",
                                                       "Bus master memory write"};

}

DecoderDeclaration NativeLpc::declaration() const {
  DecoderDeclaration d;
  d.name = "lpc";
  d.display = "LPC";
  d.version = "0.6.0";
  d.channels = {{.name = "lclk", .description = "clock", .display = "LCLK"},
                {.name = "lframe", .description = "start and abort of cycle", .display = "LFRAME"},
                {.name = "lad0", .description = "command, address and data, bit 0", .display = "LAD0"},
                {.name = "lad1", .description = "command, address and data, bit 1", .display = "LAD1"},
                {.name = "lad2", .description = "command, address and data, bit 2", .display = "LAD2"},
                {.name = "lad3", .description = "command, address and data, bit 3", .display = "LAD3"}};
  const auto add = [&d](const Kind& k, std::vector<uint32_t> rows) {
    d.classes.push_back({.id = k.cls,
                         .name = std::string(k.name),
                         .format = k.format,
                         .hexDigits = k.digits,
                         .role = k.role,
                         .rows = std::move(rows)});
  };
  for (const Kind& k : kFieldKinds) add(k, {kRowFields});
  constexpr std::array<Kind, 5> kReserved{{
      {kClassReservedStart, "Reserved start", AnnotationRole::error, kHex, 1},
      {kClassReservedType, "Reserved cycle type", AnnotationRole::error, kHex, 1},
      {kClassReservedSize, "Reserved size", AnnotationRole::error, kHex, 1},
      {kClassReservedSync, "Reserved SYNC", AnnotationRole::error, kHex, 1},
      {kClassReservedChannel, "Reserved channel", AnnotationRole::error, kHex, 1},
  }};
  for (const Kind& k : kReserved) add(k, {kRowFields, kRowErrors});
  constexpr std::array<Kind, 4> kErrors{{
      {kClassNoSync, "No SYNC", AnnotationRole::error},
      {kClassSyncError, "SYNC error", AnnotationRole::error},
      {kClassCycleCut, "Cycle cut", AnnotationRole::error},
      {kClassAbort, "Abort", AnnotationRole::error},
  }};
  for (const Kind& k : kErrors) add(k, {kRowErrors});
  for (uint32_t i = 0; i < kCycleNames.size(); ++i) {
    add({kClassIoRead + i, kCycleNames[i], AnnotationRole::data, ValueFormat::text}, {kRowCycles});
  }
  add({kClassPostCode, "POST code", AnnotationRole::data, kHex, 2}, {kRowPost});
  d.rows = {{kRowFields, "Fields"}, {kRowCycles, "Cycles"}, {kRowPost, "POST codes"}, {kRowErrors, "Errors"}};
  return d;
}

}
