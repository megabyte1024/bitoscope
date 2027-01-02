/*
 * SPDX-License-Identifier: MIT
 */

#include "native_tpiu.h"

#include <algorithm>
#include <array>
#include <optional>

#include "trace_frames.h"

namespace bitoscope::decoders_lowlevel {

using plugin::DecoderDeclaration;

DecoderDeclaration NativeTpiu::declaration() const {
  DecoderDeclaration d;
  d.name = "tpiu";
  d.display = "TPIU";
  d.version = "0.6.0";
  d.channels = {{.name = "clk", .description = "trace clock (TRACECLK)", .display = "CLK"},
                {.name = "d0", .description = "trace data 0 (TRACEDATA0)", .display = "D0"},
                {.name = "d1",
                 .description = "trace data 1, for 2 and 4 data lines",
                 .optional = true,
                 .display = "D1"},
                {.name = "d2", .description = "trace data 2, for 4 data lines", .optional = true, .display = "D2"},
                {.name = "d3", .description = "trace data 3, for 4 data lines", .optional = true, .display = "D3"}};
  d.options = traceOptions();
  declareTraceRows(d);
  d.toldLateRows = {kRowLines, kRowLog, kRowPorts, kRowEvents, kRowTime, kRowErrors, kRowBytes};
  return d;
}

std::expected<void, std::string> NativeTpiu::check(const plugin::DecodeJob& job) const {
  const bool d1 = job.channel("d1").has_value();
  const bool d2 = job.channel("d2").has_value();
  const bool d3 = job.channel("d3").has_value();
  if (d2 != d3 || (d2 && !d1)) {
    return std::unexpected("TPIU has 1, 2 or 4 data lines: D0, D0 and D1, or D0 to D3");
  }
  return {};
}

namespace {

template <size_t DataLines>
std::optional<uint64_t> readLines(plugin::DecodeInput& input, uint32_t clock,
                                  const std::array<uint32_t, DataLines>& data, FrameTrace& trace) {
  const std::array<plugin::WatchedLine, 1> lines{{{clock, plugin::Edge::any}}};
  return plugin::forEachChange(
      input, lines, data, [](uint32_t) { return true; },
      [&trace](const auto& c) {
        uint32_t levels = 0;
        for (size_t d = 0; d < DataLines; ++d) levels |= (c.sampled(d) ? 1u : 0u) << d;
        trace.clockEdge(c.at(), levels);
        return true;
      });
}

}

std::expected<void, std::string> NativeTpiu::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                             plugin::Annotations& out) {
  const auto clock = job.channel("clk");
  const auto d0 = job.channel("d0");
  if (!clock || !d0) return std::unexpected("TPIU needs CLK and D0 channels");
  const auto d1 = job.channel("d1");
  const auto d2 = job.channel("d2");
  const auto d3 = job.channel("d3");
  const auto bytes = out.output(job, "bytes");
  if (!bytes) return std::unexpected(bytes.error());
  const auto source = static_cast<uint32_t>(job.optionInt("source").value_or(1));
  const uint32_t dataLines = d3 ? 4 : d1 ? 2 : 1;
  TraceOutput output(out, *bytes, traceSettingsOf(job));
  FrameTrace trace(out, output, dataLines, source);
  auto oldestOpen = [&trace](uint64_t reached) { return trace.oldestOpen(reached); };
  input.onProgress(oldestOpen);

  std::optional<uint64_t> end;
  if (d1 && d2 && d3) {
    end = readLines<4>(input, *clock, {*d0, *d1, *d2, *d3}, trace);
  } else if (d1) {
    end = readLines<2>(input, *clock, {*d0, *d1}, trace);
  } else {
    end = readLines<1>(input, *clock, {*d0}, trace);
  }
  if (end) trace.finish(*end);
  return {};
}

}
