/*
 * SPDX-License-Identifier: MIT
 */

#include "native_espi.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

#include "espi_link.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestRest = 64;
constexpr uint64_t kMilliHzPerRestSample = 1'000'000;

enum Line : size_t { kCs, kClock, kIo0, kIo1, kIo2, kIo3, kAlert, kReset, kLines };

constexpr std::array<std::string_view, kLines> kNames{"cs", "clk", "io0", "io1", "io2", "io3", "alert", "reset"};
constexpr std::array<plugin::Edge, kLines> kEdges{plugin::Edge::any,     plugin::Edge::rising, plugin::Edge::rising,
                                                  plugin::Edge::falling, plugin::Edge::rising, plugin::Edge::rising,
                                                  plugin::Edge::falling, plugin::Edge::any};

std::optional<uint32_t> widthOf(std::string_view mode) {
  if (mode == "single") return 1;
  if (mode == "dual") return 2;
  if (mode == "quad") return 4;
  return std::nullopt;
}

}

std::expected<void, std::string> NativeEspi::check(const plugin::DecodeJob& job) const {
  const bool io2 = job.channel(kNames[kIo2]).has_value();
  const bool io3 = job.channel(kNames[kIo3]).has_value();
  if (io2 != io3) return std::unexpected("quad mode needs both 'io2' and 'io3', or neither is connected");
  if (widthOf(job.option("io_mode")) == 4u && !io2) return std::unexpected("I/O mode quad needs channels 'io2' and 'io3'");
  return {};
}

uint64_t NativeEspi::lateSamples(const plugin::DecodeJob& job) const {
  return widthOf(job.option("io_mode")) ? 0 : job.sampleRateMilliHz / kMilliHzPerRestSample;
}

std::expected<void, std::string> NativeEspi::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  std::array<plugin::WatchedLine, kLines> watched{};
  std::array<bool, kLines> bound{};
  const auto clock = job.channel(kNames[kClock]);
  for (size_t i = 0; i < kLines; ++i) {
    const auto channel = job.channel(kNames[i]);
    bound[i] = channel.has_value();
    if (!channel && i <= kIo1) return std::unexpected("eSPI needs CS, CLK, IO0 and IO1");
    watched[i] = channel ? plugin::WatchedLine{*channel, kEdges[i]}
                         : plugin::WatchedLine{clock.value_or(0), plugin::Edge::rising};
  }
  const size_t ioLines = bound[kIo2] && bound[kIo3] ? 4 : 2;

  EspiLink link(out, {.width = widthOf(job.option("io_mode")),
                      .lines = static_cast<uint8_t>((1u << ioLines) - 1),
                      .alertPin = bound[kAlert],
                      .restSamples = (std::max)(job.sampleRateMilliHz / kMilliHzPerRestSample, kShortestRest),
                      .lateSamples = lateSamples(job)});
  auto oldestOpen = [&link](uint64_t position) {
    link.advance(position);
    return link.oldestOpen();
  };
  input.onProgress(oldestOpen);

  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{},
      [&link, &bound](uint32_t levels) {
        if (bound[kReset] && (levels >> kReset & 1u) == 0) link.startInReset();
        return true;
      },
      [&link, &bound, ioLines](const auto& c) {
        const bool chipChanged = c.changed(kCs);
        if (!chipChanged && c.after(kCs)) {
          if (c.changed(kIo1)) link.ioFell(c.at());
          if (bound[kAlert] && c.changed(kAlert)) link.alertFell(c.at());
        }
        if (bound[kReset] && c.changed(kReset)) link.resetChanged(c.at(), c.after(kReset));
        if (chipChanged && !c.after(kCs)) link.select(c.at());
        if (c.changed(kClock)) {
          uint8_t io = 0;
          for (size_t i = 0; i < ioLines; ++i) {
            // WHY: Sender may change lines at clock edge itself, so level after edge can already be next value.
            io = static_cast<uint8_t>(io | (c.before(kIo0 + i) ? 1u : 0u) << i);
          }
          link.clock(c.at(), io);
        }
        if (chipChanged && c.after(kCs)) link.release(c.at());
        return true;
      });
  if (end) link.advance(*end);
  return {};
}

}
