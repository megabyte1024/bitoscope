/*
 * SPDX-License-Identifier: MIT
 */

#include "native_swo.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <optional>
#include <string_view>

#include "itm_packets.h"
#include "numbers_as_text.h"
#include "swo_line.h"
#include "swo_manchester.h"
#include "swo_rate.h"
#include "swo_stream.h"
#include "swo_uart.h"
#include "trace_frames.h"

namespace bitoscope::decoders_lowlevel {

using plugin::AnnotationRole;
using plugin::DecoderDeclaration;
using plugin::OptionType;

DecoderDeclaration NativeSwo::declaration() const {
  DecoderDeclaration d;
  d.name = "swo";
  d.display = "SWO";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "serial wire output pin (SWO)", .display = "SWO"}};
  d.options = {{.name = "encoding",
                .description = "line code set in trace unit",
                .defaultValue = "uart",
                .allowedValues = {{"uart", "UART"}, {"manchester", "Manchester"}},
                .display = "Encoding"},
               {.name = "bit_rate",
                .description = "bits per second; 0: from signal",
                .type = OptionType::integer,
                .defaultValue = "0",
                .min = 0,
                .max = 1'000'000'000,
                .display = "Bit rate"},
               {.name = "formatter",
                .description = "trace unit packs bytes into frames of 16",
                .defaultValue = "off",
                .allowedValues = {{"off", "Off"}, {"on", "On"}},
                .display = "Formatter"}};
  std::ranges::copy(traceOptions(), std::back_inserter(d.options));
  declareTraceRows(d);
  const auto lineError = [&d](uint32_t cls, std::string_view name) {
    d.classes.push_back(
        {.id = cls, .name = std::string(name), .role = AnnotationRole::error, .rows = {kRowErrors}});
  };
  lineError(kClassFramingError, "Framing error");
  lineError(kClassWrongManchester, "Wrong Manchester code");
  lineError(kClassIncompleteByte, "Incomplete byte");
  lineError(kClassNoBitRate, "Bit rate not found");
  d.toldLateRows = {kRowLines};
  return d;
}

namespace {

constexpr uint64_t kUartSamplesPerBit = 2;
constexpr uint64_t kManchesterSamplesPerBit = 6;
constexpr uint64_t kBitsOfManchesterRest = 2;
constexpr uint64_t kBitsOfUartFrame = 10;

uint64_t givenBitRate(const plugin::DecodeJob& job) {
  return static_cast<uint64_t>(job.optionInt("bit_rate").value_or(0));
}

uint64_t bitTimeOf(const plugin::DecodeJob& job, uint64_t bitRate) {
  return job.sampleRateMilliHz * kSwoSamplesFraction / (1000 * bitRate);
}

}

std::expected<void, std::string> NativeSwo::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const uint64_t bitRate = givenBitRate(job);
  const uint64_t perBit = job.option("encoding") == "manchester" ? kManchesterSamplesPerBit : kUartSamplesPerBit;
  const uint64_t least = bitRate * perBit * 1000;
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for SWO at {} bit/s: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz),
                                       display_text::withThousands(bitRate), display_text::formatFrequency(least)));
  }
  return {};
}

uint64_t NativeSwo::lateSamples(const plugin::DecodeJob& job) const {
  if (job.option("formatter") == "on") return UINT64_MAX;
  constexpr uint64_t kBytesHeld = ItmPackets::kBytesToFindHeaders + 8;
  constexpr uint64_t kBitsBetweenBytes = 30;
  const uint64_t bitRate = givenBitRate(job);
  const uint64_t bit = bitTimeOf(job, bitRate != 0 ? bitRate : kSwoSlowestBitRate);
  const uint64_t held = swoWholeSamples(kBytesHeld * kBitsBetweenBytes * bit) + 1;
  return bitRate != 0 ? held : held + job.sampleRateMilliHz / 1000;
}

namespace {

void walk(plugin::DecodeInput& input, uint32_t channel, SwoReader& reader, SwoStream& stream) {
  auto progress = [&reader, &stream](uint64_t position) {
    reader.advance(position);
    stream.restUntil(reader.restingUntil(position));
    const uint64_t open = stream.oldestOpen((std::min)(position, reader.oldestOpen()));
    return (std::min)(open, reader.oldestOpen());
  };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{channel, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&reader](uint32_t levels) {
        reader.start((levels & 1u) != 0);
        return true;
      },
      [&reader](const auto& c) {
        reader.edge(c.at(), c.after(0));
        return true;
      });
  if (!end) return;
  reader.finish(*end);
  stream.restUntil(reader.restingUntil(*end));
  stream.finish(*end);
}

}

std::expected<void, std::string> NativeSwo::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("SWO needs its line");
  const auto bytes = out.output(job, "bytes");
  if (!bytes) return std::unexpected(bytes.error());
  const bool manchester = job.option("encoding") == "manchester";
  const uint64_t bitRate = givenBitRate(job);
  const uint64_t given = bitRate != 0 ? bitTimeOf(job, bitRate) : 0;

  TraceOutput trace(out, *bytes, traceSettingsOf(job));
  std::optional<FrameTrace> frames;
  if (job.option("formatter") == "on") {
    frames.emplace(out, trace, 1, static_cast<uint32_t>(job.optionInt("source").value_or(1)));
  }
  SwoStream stream(out, trace, frames ? &*frames : nullptr, kClassFramingError,
                   manchester ? kBitsOfManchesterRest : kBitsOfUartFrame);

  if (manchester) {
    SwoManchester reader(stream, given, job.sampleRateMilliHz, {kClassWrongManchester, kClassIncompleteByte});
    walk(input, *line, reader, stream);
    return {};
  }
  SwoUart uart(stream, kClassFramingError);
  if (given != 0) {
    uart.setBitTime(given);
    walk(input, *line, uart, stream);
    return {};
  }
  SwoRateFinder finder(stream, uart, job.sampleRateMilliHz, kClassNoBitRate);
  walk(input, *line, finder, stream);
  return {};
}

}
