/*
 * SPDX-License-Identifier: MIT
 */

#include "native_lpc.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>

#include "lpc_bus.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestRest = 64;
constexpr uint64_t kMilliHzPerRestSample = 1'000'000;
constexpr size_t kClock = 0;
constexpr size_t kFrame = 1;
constexpr size_t kFirstData = 2;
constexpr size_t kDataLines = 4;

}

std::expected<void, std::string> NativeLpc::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  constexpr std::array<std::string_view, kFirstData + kDataLines> kNames{"lclk", "lframe", "lad0",
                                                                         "lad1", "lad2",   "lad3"};
  std::array<plugin::WatchedLine, kNames.size()> watched{};
  for (size_t i = 0; i < kNames.size(); ++i) {
    const auto channel = job.channel(kNames[i]);
    if (!channel) return std::unexpected("LPC needs LCLK, LFRAME and LAD0 to LAD3");
    watched[i] = {*channel, plugin::Edge::rising};
  }

  LpcBus bus(out, (std::max)(job.sampleRateMilliHz / kMilliHzPerRestSample, kShortestRest));
  auto oldestOpen = [&bus](uint64_t position) {
    bus.advance(position);
    return bus.oldestOpen();
  };
  input.onProgress(oldestOpen);

  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&bus](const auto& c) {
        if (c.changed(kClock)) {
          uint8_t lad = 0;
          for (size_t i = 0; i < kDataLines; ++i) {
            // WHY: Sender may change lines at clock edge itself, so level after edge can already be next value.
            lad = static_cast<uint8_t>(lad | (c.before(kFirstData + i) ? 1u : 0u) << i);
          }
          bus.clock(c.at(), c.before(kFrame), lad);
        }
        if (c.changed(kFrame)) bus.frameRose(c.at());
        return true;
      });
  if (end) bus.advance(*end);
  return {};
}

}
