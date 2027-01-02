/*
 * SPDX-License-Identifier: MIT
 */

#include "native_sent.h"

#include <array>
#include <cstdint>
#include <format>
#include <limits>
#include <string_view>

#include "numbers_as_text.h"
#include "sent_line.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeSent::declaration() const {
  DecoderDeclaration d;
  d.name = "sent";
  d.display = "SENT";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "data line, high when idle", .display = "SENT"}};
  d.options = {
      {.name = "data_nibbles",
       .description = "data nibbles per message; auto: from line, needs right CRC",
       .defaultValue = "auto",
       .allowedValues = {"auto", "1", "2", "3", "4", "5", "6"},
       .display = "Data nibbles"},
      {.name = "pause_pulse",
       .description = "pause pulse between CRC and next calibration pulse",
       .defaultValue = "auto",
       .allowedValues = {"auto", "yes", "no"},
       .display = "Pause pulse"},
      {.name = "tick_ns",
       .description = "nominal tick in nanoseconds, 0: from calibration pulse",
       .type = plugin::OptionType::integer,
       .defaultValue = "0",
       .min = 0,
       .max = SentTiming::kLongestTickNs,
       .display = "Nominal tick, ns"},
      {.name = "crc",
       .description = "CRC of message: recommended since 2010, legacy before",
       .defaultValue = "recommended",
       .allowedValues = {{"recommended", "Recommended"}, {"legacy", "Legacy"}},
       .display = "CRC"},
      {.name = "format",
       .description = "meaning of 6 data nibbles (high_speed: 4)",
       .defaultValue = "nibbles",
       .allowedValues = {{"nibbles", "Nibbles"},
                         {"two_channels", "Two 12-bit channels (H.1)"},
                         {"secure_sensor", "Single secure sensor (H.4)"},
                         {"high_speed", "High-speed 12-bit (H.3)"}},
       .display = "Format"},
      {.name = "serial",
       .description = "slow channel in bits 2 and 3 of status nibble",
       .defaultValue = "auto",
       .allowedValues = {{"auto", "Short and enhanced messages"}, {"none", "None"}},
       .display = "Serial messages"}};
  const auto on = [](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                     ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    return plugin::AnnotationClass{
        .id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}};
  };
  d.classes = {
      on(kRowPulses, kClassCalibration, "Calibration", AnnotationRole::start),
      on(kRowPulses, kClassStatus, "Status", AnnotationRole::control, ValueFormat::hex, 1),
      on(kRowPulses, kClassData, "Data", AnnotationRole::data, ValueFormat::hex, 1),
      on(kRowPulses, kClassCrc, "CRC", AnnotationRole::info, ValueFormat::hex, 1),
      on(kRowPulses, kClassPause, "Pause", AnnotationRole::info),
      on(kRowMessages, kClassMessage, "Data", AnnotationRole::data, ValueFormat::text),
      on(kRowMessages, kClassChannels, "Channel 1", AnnotationRole::data, ValueFormat::text),
      on(kRowSerial, kClassSerialMessage, "Message", AnnotationRole::data, ValueFormat::text),
      on(kRowSerialId, kClassSerialId, "ID", AnnotationRole::address, ValueFormat::hex),
      on(kRowErrors, kClassWrongCrc, "Wrong CRC", AnnotationRole::error),
      on(kRowErrors, kClassWrongSerialCrc, "Wrong CRC of serial message", AnnotationRole::error),
      on(kRowErrors, kClassNibbleOutOfRange, "Nibble out of range", AnnotationRole::error, ValueFormat::text),
      on(kRowErrors, kClassMessageCut, "Message cut", AnnotationRole::error),
      on(kRowErrors, kClassCalibrationChanged, "Calibration changed", AnnotationRole::error, ValueFormat::text),
      on(kRowErrors, kClassNoCalibration, "No calibration pulse", AnnotationRole::error),
      on(kRowErrors, kClassWrongInvertedNibble, "Wrong inverted nibble", AnnotationRole::error),
  };
  d.rows = {{kRowPulses, "Pulses"},
            {kRowMessages, "Messages"},
            {kRowSerialId, "Serial ID"},
            {kRowSerial, "Serial"},
            {kRowErrors, "Errors"}};
  d.outputs = {{.name = "messages",
                .description = "status and data nibbles of each message",
                .type = plugin::StreamType::packets,
                .width = 4,
                .display = "Messages",
                .carries = "sent"}};
  return d;
}

std::expected<void, std::string> NativeSent::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t tickNs = static_cast<uint64_t>(job.optionInt("tick_ns").value_or(0));
  const uint64_t least = SentTiming::lowestRateMilliHz(tickNs);
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for SENT: at least {} is needed{}",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(least),
                                       tickNs == 0 ? ", or set tick_ns when tick is longer than 2'500 ns" : ""));
  }
  const auto format = job.option("format");
  const auto nibbles = job.option("data_nibbles");
  const std::string_view needed = format == "high_speed" ? "4" : "6";
  if (format != "nibbles" && nibbles != "auto" && nibbles != needed) {
    return std::unexpected(std::format("format '{}' has {} data nibbles", format, needed));
  }
  return {};
}

uint64_t NativeSent::lateSamples(const plugin::DecodeJob& job) const { return SentSetup(job).lateSamples(); }

std::expected<void, std::string> NativeSent::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("SENT needs its data line");
  const auto messages = out.output(job, "messages");
  if (!messages) return std::unexpected(messages.error());
  SentLine sent(SentSetup(job), out, *messages);
  auto progress = [&sent](uint64_t position) { return sent.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::falling}}}, std::array<uint32_t, 0>{},
      [](uint32_t) { return true; },
      [&sent](const auto& c) {
        sent.fall(c.at());
        return true;
      });
  if (end) sent.finish(*end);
  return {};
}

}
