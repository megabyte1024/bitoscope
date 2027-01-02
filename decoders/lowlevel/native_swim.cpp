/*
 * SPDX-License-Identifier: MIT
 */

#include "native_swim.h"

#include <array>
#include <format>
#include <string_view>

#include "numbers_as_text.h"
#include "swim_line.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::ValueFormat;

DecoderDeclaration NativeSwim::declaration() const {
  DecoderDeclaration d;
  d.name = "swim";
  d.display = "SWIM";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "SWIM pin, high when idle", .display = "SWIM"}};
  const auto add = [&d](uint32_t row, uint32_t id, std::string_view name, AnnotationRole role,
                        ValueFormat format = ValueFormat::none, uint32_t digits = 0) {
    d.classes.push_back(
        {.id = id, .name = std::string(name), .format = format, .hexDigits = digits, .role = role, .rows = {row}});
  };
  add(kRowBits, kClassBit, "", AnnotationRole::bit, ValueFormat::decimal);
  add(kRowBytes, kClassSrst, "SRST", AnnotationRole::control);
  add(kRowBytes, kClassRotf, "ROTF", AnnotationRole::control);
  add(kRowBytes, kClassWotf, "WOTF", AnnotationRole::control);
  add(kRowBytes, kClassReserved, "Reserved command", AnnotationRole::info, ValueFormat::decimal);
  add(kRowBytes, kClassHostByte, "Host byte", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowBytes, kClassChipByte, "Chip byte", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowFields, kClassCount, "Number of bytes", AnnotationRole::info, ValueFormat::decimal);
  add(kRowFields, kClassAddress, "Address", AnnotationRole::address, ValueFormat::hex, 6);
  add(kRowFields, kClassDataRead, "Data read", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowFields, kClassDataWritten, "Data written", AnnotationRole::data, ValueFormat::hex, 2);
  add(kRowOperations, kClassSystemReset, "System reset", AnnotationRole::control);
  add(kRowOperations, kClassRead, "Read", AnnotationRole::data, ValueFormat::text);
  add(kRowOperations, kClassWrite, "Write", AnnotationRole::data, ValueFormat::text);
  add(kRowControl, kClassEntry, "Entry sequence", AnnotationRole::start);
  add(kRowControl, kClassSync, "Synchronization frame", AnnotationRole::ok);
  add(kRowControl, kClassReset, "Communication reset", AnnotationRole::start);
  add(kRowErrors, kClassParity, "Wrong parity", AnnotationRole::error);
  add(kRowErrors, kClassNack, "NACK", AnnotationRole::error);
  add(kRowErrors, kClassNoAck, "No ACK", AnnotationRole::error);
  add(kRowErrors, kClassIncomplete, "Incomplete frame", AnnotationRole::error);
  add(kRowErrors, kClassWrongPulse, "Wrong pulse", AnnotationRole::error);
  add(kRowErrors, kClassCut, "Operation cut", AnnotationRole::error);
  d.rows = {{kRowBits, "Bits"},           {kRowBytes, "Bytes"},     {kRowFields, "Fields"},
            {kRowOperations, "Operations"}, {kRowControl, "Control"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeSwim::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for SWIM: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeSwim::lateSamples(const plugin::DecodeJob& job) const {
  return SwimTimes(job.sampleRateMilliHz).lateness;
}

std::expected<void, std::string> NativeSwim::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("SWIM needs its line");
  SwimLine swim(SwimTimes(job.sampleRateMilliHz), out);
  auto progress = [&swim](uint64_t position) { return swim.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&swim](uint32_t levels) {
        swim.start((levels & 1u) != 0);
        return true;
      },
      [&swim](const auto& c) {
        swim.change(c.at(), c.after(0));
        return true;
      });
  if (end) swim.finish(*end);
  return {};
}

}
