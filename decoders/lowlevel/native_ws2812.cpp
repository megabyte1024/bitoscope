/*
 * SPDX-License-Identifier: MIT
 */

#include "native_ws2812.h"

#include <array>
#include <format>

#include "numbers_as_text.h"
#include "ws2812_classes.h"
#include "ws2812_line.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeWs2812::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "ws2812";
  d.display = "WS2812";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "data input of LED chain, low when idle", .display = "Line"}};
  d.options = {{.name = "colors",
                .description = "order of colors in data of one LED",
                .defaultValue = "grb",
                .allowedValues = {{"grb", "GRB"}, {"rgb", "RGB"}, {"grbw", "GRBW"}, {"rgbw", "RGBW"}},
                .display = "Color order"}};
  d.classes = ws2812::classes();
  d.rows = {{ws2812::kRowBits, "Bits"},
            {ws2812::kRowColors, "Colors"},
            {ws2812::kRowFrames, "Frames"},
            {ws2812::kRowErrors, "Errors"}};
  return d;
}

std::expected<void, std::string> NativeWs2812::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  if (job.sampleRateMilliHz < kLowestRateMilliHz) {
    return std::unexpected(std::format("sample rate {} is too low for WS2812: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::formatFrequency(kLowestRateMilliHz)));
  }
  return {};
}

uint64_t NativeWs2812::lateSamples(const plugin::DecodeJob& job) const {
  return Ws2812Times(job.sampleRateMilliHz).lateness;
}

std::expected<void, std::string> NativeWs2812::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                      plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("WS2812 needs its line");
  const auto chosen = job.options.find("colors");
  const std::string order = chosen == job.options.end() ? std::string("grb") : chosen->second;
  Ws2812Line strip(Ws2812Times(job.sampleRateMilliHz), order, out);
  auto progress = [&strip](uint64_t position) { return strip.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&strip](uint32_t levels) {
        strip.start((levels & 1u) != 0);
        return true;
      },
      [&strip](const auto& c) {
        strip.edge(c.at(), c.after(0));
        return true;
      });
  if (end) strip.finish(*end);
  return {};
}

}
