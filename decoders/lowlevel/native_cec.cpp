/*
 * SPDX-License-Identifier: MIT
 */

#include "native_cec.h"

#include <array>
#include <format>

#include "cec_commands.h"
#include "cec_line.h"
#include "numbers_as_text.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeCec::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "cec";
  d.display = "HDMI-CEC";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "CEC line of HDMI", .display = "Line"}};
  d.classes = cecClasses();
  d.rows = {{kRowBits, "Bits"}, {kRowBlocks, "Blocks"}, {kRowMessages, "Messages"}, {kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeCec::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for HDMI-CEC: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeCec::lateSamples(const plugin::DecodeJob& job) const { return CecTimes(job.sampleRateMilliHz).lateness; }

std::expected<void, std::string> NativeCec::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("HDMI-CEC needs its line");
  CecLine cec(CecTimes(job.sampleRateMilliHz), out);
  auto progress = [&cec](uint64_t position) { return cec.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&cec](uint32_t levels) {
        cec.start((levels & 1u) != 0);
        return true;
      },
      [&cec](const auto& c) {
        cec.edge(c.at(), c.after(0));
        return true;
      });
  if (end) cec.finish(*end);
  return {};
}

}
