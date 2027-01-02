/*
 * SPDX-License-Identifier: MIT
 */

#include "native_onewire.h"

#include <array>
#include <cstdint>
#include <format>
#include <string_view>

#include "numbers_as_text.h"
#include "onewire_bus.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeOneWire::declaration() const {
  DecoderDeclaration d;
  d.name = "onewire";
  d.display = "1-Wire";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "data line, high when idle", .display = "1-Wire"}};
  const auto on = [](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                     ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    return plugin::AnnotationClass{
        .id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}};
  };
  d.classes = {
      on(kRowBytes, kClassByte, "Byte", AnnotationRole::data, ValueFormat::hex, 2),
      on(kRowBus, kClassReset, "Reset", AnnotationRole::start),
      on(kRowBus, kClassPresence, "Presence", AnnotationRole::ok),
      on(kRowBus, kClassNoPresence, "No presence", AnnotationRole::error),
      on(kRowRom, kClassReadRom, "Read ROM", AnnotationRole::control),
      on(kRowRom, kClassMatchRom, "Match ROM", AnnotationRole::control),
      on(kRowRom, kClassSkipRom, "Skip ROM", AnnotationRole::control),
      on(kRowRom, kClassSearchRom, "Search ROM", AnnotationRole::control),
      on(kRowRom, kClassAlarmSearch, "Alarm search", AnnotationRole::control),
      on(kRowRom, kClassResume, "Resume", AnnotationRole::control),
      on(kRowRom, kClassOverdriveSkip, "Overdrive skip", AnnotationRole::control),
      on(kRowRom, kClassOverdriveMatch, "Overdrive match", AnnotationRole::control),
      on(kRowRom, kClassUnknownCommand, "Unknown command", AnnotationRole::info, ValueFormat::hex, 2),
      on(kRowRom, kClassRomCode, "ROM code", AnnotationRole::address, ValueFormat::text),
      on(kRowRom, kClassNoAnswer, "No answer", AnnotationRole::info),
      on(kRowErrors, kClassWrongCrc, "Wrong CRC", AnnotationRole::error),
      on(kRowErrors, kClassIncompleteByte, "Incomplete byte", AnnotationRole::error),
      on(kRowErrors, kClassIncompleteRomCode, "Incomplete ROM code", AnnotationRole::error),
      on(kRowErrors, kClassWrongLowTime, "Wrong low time", AnnotationRole::error),
      on(kRowErrors, kClassRateTooLow, "Sample rate too low for overdrive", AnnotationRole::error),
      on(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal),
  };
  d.rows = {{kRowBits, "Bits"}, {kRowBytes, "Bytes"}, {kRowBus, "Bus"}, {kRowRom, "ROM"}, {kRowErrors, "Errors"}};
  d.outputs = {{.name = "transfers",
                .description = "presence and bytes behind ROM part, from reset to reset",
                .type = plugin::StreamType::packets,
                .width = 8,
                .display = "Transfers",
                .carries = "onewire"}};
  return d;
}

std::expected<void, std::string> NativeOneWire::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < OneWireTiming::kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for 1-Wire: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(OneWireTiming::kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeOneWire::lateSamples(const plugin::DecodeJob& job) const {
  return OneWireTiming(job.sampleRateMilliHz).overdriveProof;
}

std::expected<void, std::string> NativeOneWire::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                       plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("1-Wire needs its data line");
  const auto transfers = out.output(job, "transfers");
  if (!transfers) return std::unexpected(transfers.error());
  OneWireBus bus(OneWireTiming(job.sampleRateMilliHz), out, *transfers);
  auto progress = [&bus](uint64_t position) { return bus.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&bus](uint32_t levels) {
        bus.start((levels & 1u) != 0);
        return true;
      },
      [&bus](const auto& c) {
        bus.change(c.at(), c.after(0));
        return true;
      });
  if (end) bus.finish(*end);
  return {};
}

}
