/*
 * SPDX-License-Identifier: MIT
 */

#include "native_psi5.h"

#include <array>
#include <format>
#include <string_view>

#include "numbers_as_text.h"
#include "psi5_frame.h"
#include "psi5_line.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;
using plugin::ValueFormat;

namespace {

constexpr uint32_t kMostPayloadBits = 28;
constexpr uint64_t kSamplesPerBit = 8;

plugin::DecoderOption bitsOption(std::string_view name, std::string_view description, std::string_view display,
                                 int64_t absent, int64_t least, int64_t most) {
  return {.name = std::string(name),
          .description = std::string(description),
          .type = OptionType::integer,
          .defaultValue = std::to_string(absent),
          .min = least,
          .max = most,
          .display = std::string(display)};
}

plugin::AnnotationClass classOf(uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                                ValueFormat format = ValueFormat::none, uint32_t digits = 0,
                                std::string_view digitsOption = {}) {
  return {.id = id,
          .name = std::string(name),
          .format = format,
          .hexDigits = digits,
          .hexDigitsOption = std::string(digitsOption),
          .role = role,
          .rows = {row}};
}

}

DecoderDeclaration NativePsi5::declaration() const {
  DecoderDeclaration d;
  d.name = "psi5";
  d.display = "PSI5";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "output of PSI5 receiver", .display = "Line"},
                {.name = "sync", .description = "synchronization pulses, high while pulse lasts", .optional = true,
                 .display = "Sync"}};
  d.options = {
      {.name = "bit_rate",
       .description = "bits per second; auto: from start bits",
       .defaultValue = "auto",
       .allowedValues = {{"auto", "Auto"}, {"125000", "125 kbit/s"}, {"189000", "189 kbit/s"}},
       .display = "Bit rate"},
      bitsOption("data_bits", "bits of main data region", "Data bits", 10, 10, 24),
      bitsOption("data_b_bits", "bits of data region B", "Data B bits", 0, 0, 12),
      bitsOption("status_bits", "bits of sensor status", "Status bits", 0, 0, 2),
      bitsOption("frame_control_bits", "bits of frame control", "Frame control bits", 0, 0, 4),
      {.name = "messaging",
       .description = "bits M0 and M1 of serial channel in every frame",
       .defaultValue = "no",
       .allowedValues = {{"no", "No"}, {"yes", "Yes"}},
       .display = "Serial channel"},
      {.name = "error_check",
       .description = "what ends every frame",
       .defaultValue = "parity",
       .allowedValues = {{"parity", "Parity bit"}, {"crc", "CRC of 3 bits"}},
       .display = "Error check"}};
  constexpr auto hex = ValueFormat::hex;
  constexpr auto number = ValueFormat::decimal;
  d.classes = {
      classOf(kRowBits, kClassBit, "", AnnotationRole::bit, number),
      classOf(kRowFields, kClassStart, "Start", AnnotationRole::start),
      classOf(kRowFields, kClassMessaging, "Messaging", AnnotationRole::info, number),
      classOf(kRowFields, kClassFrameControl, "Frame control", AnnotationRole::control, hex, 0, "frame_control_bits"),
      classOf(kRowFields, kClassStatus, "Status", AnnotationRole::control, number),
      classOf(kRowFields, kClassDataB, "Data B", AnnotationRole::data, hex, 0, "data_b_bits"),
      classOf(kRowFields, kClassDataA, "Data value", AnnotationRole::data, ValueFormat::text),
      classOf(kRowFields, kClassParity, "Parity", AnnotationRole::info, number),
      classOf(kRowFields, kClassCrc, "CRC", AnnotationRole::info, hex, 1),
      classOf(kRowFrames, kClassData, "Data", AnnotationRole::data, hex, 0, "data_bits"),
      classOf(kRowFrames, kClassSensorReady, "Sensor ready", AnnotationRole::ok),
      classOf(kRowFrames, kClassSensorReadyUnlocked, "Sensor ready but unlocked", AnnotationRole::control),
      classOf(kRowFrames, kClassSensorBusy, "Sensor busy", AnnotationRole::control),
      classOf(kRowFrames, kClassServiceMode, "Sensor in service mode", AnnotationRole::control),
      classOf(kRowFrames, kClassSensorDefect, "Sensor defect", AnnotationRole::error),
      classOf(kRowFrames, kClassResponseOk, "Response OK", AnnotationRole::ok),
      classOf(kRowFrames, kClassResponseError, "Response error", AnnotationRole::error),
      classOf(kRowFrames, kClassReservedCode, "Reserved code", AnnotationRole::info, hex, 3),
      classOf(kRowFrames, kClassBlockId, "Block ID", AnnotationRole::address, number),
      classOf(kRowFrames, kClassDataNibble, "Data nibble", AnnotationRole::data, hex, 1),
      classOf(kRowSlots, kClassSlotDelay, "Delay from sync, us", AnnotationRole::info, number),
      classOf(kRowSerialId, kClassSerialId, "ID", AnnotationRole::address, hex),
      classOf(kRowSerial, kClassSerialMessage, "Message", AnnotationRole::data, ValueFormat::text),
      classOf(kRowErrors, kClassWrongStartBits, "Wrong start bits", AnnotationRole::error),
      classOf(kRowErrors, kClassWrongManchester, "Wrong Manchester code", AnnotationRole::error),
      classOf(kRowErrors, kClassFrameTooShort, "Frame too short, bits", AnnotationRole::error, number),
      classOf(kRowErrors, kClassFrameTooLong, "Frame too long, bits", AnnotationRole::error, number),
      classOf(kRowErrors, kClassGapTooShort, "Gap too short", AnnotationRole::error),
      classOf(kRowErrors, kClassWrongParity, "Wrong parity", AnnotationRole::error),
      classOf(kRowErrors, kClassWrongCrc, "Wrong CRC", AnnotationRole::error),
      classOf(kRowErrors, kClassWrongSerialCrc, "Wrong CRC of serial message", AnnotationRole::error),
  };
  d.rows = {{kRowBits, "Bits"},        {kRowFields, "Fields"},
            {kRowFrames, "Frames"},    {kRowSlots, "Time slots", "sync"},
            {kRowSerialId, "Serial ID"}, {kRowSerial, "Serial"},
            {kRowErrors, "Errors"}};
  d.outputs = {{.name = "words",
                .description = "main data of every frame without error",
                .type = plugin::StreamType::words,
                .widthOption = "data_bits",
                .display = "Words",
                .carries = "psi5"}};
  return d;
}

std::expected<void, std::string> NativePsi5::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t bitRate = job.option("bit_rate") == "125000" ? 125'000 : 189'000;
  const uint64_t least = bitRate * kSamplesPerBit * 1000;
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for PSI5 at {} kbit/s: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz), bitRate / 1000,
                                       display_text::formatFrequency(least)));
  }
  const uint32_t payload = Psi5Layout(job).payloadBits();
  if (payload > kMostPayloadBits) {
    return std::unexpected(std::format("payload of {} bits is too long for PSI5: at most {}", payload, kMostPayloadBits));
  }
  return {};
}

uint64_t NativePsi5::lateSamples(const plugin::DecodeJob& job) const { return Psi5Timing(job).lateSamples(); }

std::expected<void, std::string> NativePsi5::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("PSI5 needs its line");
  const auto sync = job.channel("sync");
  const auto words = out.output(job, "words");
  if (!words) return std::unexpected(words.error());
  Psi5Frames frames(Psi5Layout(job), job.sampleRateMilliHz, sync.has_value(), out, *words);
  Psi5Line psi5(Psi5Timing(job), frames);
  auto progress = [&psi5](uint64_t position) { return psi5.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input,
      std::array<plugin::WatchedLine, 2>{{{*line, plugin::Edge::any}, {sync.value_or(*line), plugin::Edge::rising}}},
      std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&psi5, &frames, hasSync = sync.has_value()](const auto& c) {
        if (hasSync && c.changed(1)) frames.syncPulse(c.at());
        if (c.changed(0)) psi5.edge(c.at(), c.after(0));
        return true;
      });
  if (end) psi5.finish(*end);
  return {};
}

}
