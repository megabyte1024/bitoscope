/*
 * SPDX-License-Identifier: MIT
 */

#include "native_dali.h"

#include <array>
#include <format>

#include "dali_commands.h"
#include "dali_frames.h"
#include "dali_line.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeDali::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "dali";
  d.display = "DALI";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "DALI bus as digital signal", .display = "Line"}};
  d.options = {{.name = "idle",
                .description = "level of resting line",
                .defaultValue = "high",
                .allowedValues = {{"high", "High"}, {"low", "Low"}},
                .display = "Idle level"}};
  d.classes = daliClasses();
  d.rows = {{kRowBits, "Bits"}, {kRowFields, "Fields"}, {kRowCommands, "Commands"},
            {kRowAnswers, "Answers"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeDali::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for DALI: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeDali::lateSamples(const plugin::DecodeJob& job) const { return DaliTimes(job.sampleRateMilliHz).lateness; }

std::expected<void, std::string> NativeDali::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("DALI needs its line");
  const bool restsHigh = job.option("idle") != "low";
  const DaliTimes times(job.sampleRateMilliHz);
  DaliFrames frames(times, out);
  DaliLine bus(times, frames);
  auto progress = [&bus](uint64_t position) { return bus.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&bus, restsHigh](uint32_t levels) {
        bus.start(((levels & 1u) != 0) == restsHigh);
        return true;
      },
      [&bus, restsHigh](const auto& c) {
        bus.edge(c.at(), c.after(0) == restsHigh);
        return true;
      });
  if (end) bus.finish(*end);
  return {};
}

}
