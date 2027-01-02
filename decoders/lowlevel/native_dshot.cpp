/*
 * SPDX-License-Identifier: MIT
 */

#include "native_dshot.h"

#include <array>
#include <format>

#include "dshot_classes.h"
#include "dshot_line.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeDshot::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "dshot";
  d.display = "DShot";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "signal to one motor controller (ESC)", .display = "Line"}};
  d.classes = dshot::classes();
  d.rows = {{dshot::kRowBits, "Bits"},
            {dshot::kRowFields, "Fields"},
            {dshot::kRowFrames, "Frames"},
            {dshot::kRowAnswers, "Answers"},
            {dshot::kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeDshot::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for DShot: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeDshot::lateSamples(const plugin::DecodeJob& job) const {
  return DshotTimes(job.sampleRateMilliHz).lateness;
}

std::expected<void, std::string> NativeDshot::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                     plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("DShot needs its line");
  DshotLine wire(DshotTimes(job.sampleRateMilliHz), out);
  auto progress = [&wire](uint64_t position) { return wire.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&wire](uint32_t levels) {
        wire.start((levels & 1u) != 0);
        return true;
      },
      [&wire](const auto& c) {
        wire.edge(c.at(), c.after(0));
        return true;
      });
  if (end) wire.finish(*end);
  return {};
}

}
