/*
 * SPDX-License-Identifier: MIT
 */

#include "native_i3c.h"

#include <algorithm>
#include <array>
#include <cstdint>

#include "i3c_bus.h"
#include "i3c_lines.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestI2cClockHighNs = 260;
constexpr uint64_t kRestMs = 10;

uint64_t shortHighSamples(uint64_t rateMilliHz) {
  constexpr uint64_t kPicoPerNano = 1'000'000'000'000;
  return (std::min<uint64_t>)(rateMilliHz, UINT64_MAX / kShortestI2cClockHighNs) * kShortestI2cClockHighNs /
         kPicoPerNano;
}

uint64_t restSamples(uint64_t rateMilliHz) {
  constexpr uint64_t kSmallestRest = 64;
  return (std::max)(rateMilliHz / (1'000'000 / kRestMs), kSmallestRest);
}

}

std::expected<void, std::string> NativeI3c::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto scl = job.channel("scl");
  const auto sda = job.channel("sda");
  if (!scl || !sda) return std::unexpected("I3C needs both SCL and SDA");
  I3cBus bus(out, shortHighSamples(job.sampleRateMilliHz), job.option("show_bits") != "no");
  I3cLines lines(bus, restSamples(job.sampleRateMilliHz));
  auto oldestOpen = [&lines](uint64_t position) {
    lines.advance(position);
    return lines.oldestOpen();
  };
  input.onProgress(oldestOpen);

  const std::array<plugin::WatchedLine, 2> watched{{{*scl, plugin::Edge::any}, {*sda, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&lines](const auto& c) {
        lines.change(c.at(), c.before(0), c.before(1), c.after(0), c.after(1));
        return true;
      });
  if (end) lines.finish(*end);
  return {};
}

}
