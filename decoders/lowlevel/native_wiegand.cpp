/*
 * SPDX-License-Identifier: MIT
 */

#include "native_wiegand.h"

#include <array>
#include <format>

#include "numbers_as_text.h"
#include "wiegand_formats.h"
#include "wiegand_lines.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeWiegand::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "wiegand";
  d.display = "Wiegand";
  d.version = "0.6.0";
  d.channels = {{.name = "d0", .description = "data line of zeros", .display = "D0"},
                {.name = "d1", .description = "data line of ones", .display = "D1"}};
  d.options = {{.name = "idle",
                .description = "level of resting lines",
                .defaultValue = "high",
                .allowedValues = {{"high", "High"}, {"low", "Low"}},
                .display = "Idle level"},
               {.name = "format",
                .description = "how messages are read as card numbers and keys",
                .defaultValue = "auto",
                .allowedValues = {{"auto", "Automatic"}, {"h10302", "H10302 for 37 bits"}, {"none", "Numbers only"}},
                .display = "Format"}};
  d.classes = wiegandClasses();
  d.rows = {{kRowBits, "Bits"}, {kRowFields, "Fields"}, {kRowMessages, "Messages"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeWiegand::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for Wiegand: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeWiegand::lateSamples(const plugin::DecodeJob& job) const {
  return WiegandTimes(job.sampleRateMilliHz).lateness;
}

std::expected<void, std::string> NativeWiegand::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                       plugin::Annotations& out) {
  const auto d0 = job.channel("d0");
  const auto d1 = job.channel("d1");
  if (!d0 || !d1) return std::unexpected("Wiegand needs D0 and D1");
  const uint32_t idle = job.option("idle") == "low" ? 0 : 1;
  const std::string_view format = job.option("format");
  const WiegandLayout layout = format == "none"     ? WiegandLayout::numbersOnly
                               : format == "h10302" ? WiegandLayout::h10302
                                                    : WiegandLayout::byLength;
  const WiegandTimes times(job.sampleRateMilliHz);
  WiegandMessages messages(layout, out);
  WiegandLines lines(times, messages, out);
  auto progress = [&lines](uint64_t position) { return lines.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 2>{{{*d0, plugin::Edge::any}, {*d1, plugin::Edge::any}}},
      std::array<uint32_t, 0>{},
      [&lines, idle](uint32_t levels) {
        lines.start((levels & 1u) != idle, (levels >> 1 & 1u) != idle);
        return true;
      },
      [&lines, idle](const auto& c) {
        lines.change(c.at(), c.after(0) != (idle != 0), c.after(1) != (idle != 0));
        return true;
      });
  if (end) lines.finish(*end);
  return {};
}

}
