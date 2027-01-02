/*
 * SPDX-License-Identifier: MIT
 */

#include "native_rffe.h"

#include <algorithm>
#include <array>
#include <cstdint>

#include "mipi_lines.h"
#include "rffe_bus.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestRest = 64;
constexpr uint64_t kMilliHzPerRestSample = 1'000'000;

}

std::expected<void, std::string> NativeRffe::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                    plugin::Annotations& out) {
  const auto sclk = job.channel("sclk");
  const auto sdata = job.channel("sdata");
  if (!sclk || !sdata) return std::unexpected("RFFE needs both SCLK and SDATA");
  RffeBus bus(out, job.option("show_bits") != "no");
  MipiLines lines(bus, (std::max)(job.sampleRateMilliHz / kMilliHzPerRestSample, kShortestRest));
  auto oldestOpen = [&lines, &bus](uint64_t position) {
    lines.advance(position);
    return (std::min)(lines.oldestOpen(), bus.oldestOpen());
  };
  input.onProgress(oldestOpen);

  const std::array<plugin::WatchedLine, 2> watched{{{*sclk, plugin::Edge::any}, {*sdata, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{}, [](uint32_t) { return true; },
      [&lines](const auto& c) {
        lines.change(c.at(), c.before(0), c.before(1), c.after(0), c.after(1));
        return true;
      });
  if (end) lines.advance(*end);
  return {};
}

}
