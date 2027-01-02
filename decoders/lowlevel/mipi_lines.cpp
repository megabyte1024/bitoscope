/*
 * SPDX-License-Identifier: MIT
 */

#include "mipi_lines.h"

#include <algorithm>
#include <array>
#include <format>

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kShortestRest = 64;
constexpr uint64_t kMilliHzPerRestSample = 1'000'000;

}

void MipiLines::change(uint64_t at, bool sclkWas, bool sdataWas, bool sclkNow, bool sdataNow) {
  advance(at);
  lastChange_ = at;
  rested_ = false;
  if (!sclkWas && sclkNow) clockRose(at, sdataWas);
  if (sclkWas && !sclkNow) clockFell(at, sdataWas);
  if (!sclkNow && sdataWas != sdataNow) dataChangedWhileClockLow(at, sdataNow);
}

void MipiLines::clockRose(uint64_t at, bool sdataBefore) {
  // WHY: Target may put its bit out after falling edge (synchronous read), so it is read before next rise.
  if (waitsForNextRise_) listener_.bit({*clockRise_, at, sdataBefore});
  waitsForNextRise_ = false;
  listener_.clockStarts(at, sdataBefore);
  clockRise_ = at;
  pulse_.reset();
}

void MipiLines::clockFell(uint64_t at, bool sdataBefore) {
  if (!clockRise_) return;
  if (listener_.targetDrivesNext()) {
    waitsForNextRise_ = true;
    return;
  }
  listener_.bit({*clockRise_, at, sdataBefore});
  clockRise_.reset();
}

void MipiLines::dataChangedWhileClockLow(uint64_t at, bool level) {
  if (level) {
    pulse_ = at;
    return;
  }
  if (!pulse_) return;
  clockRise_.reset();
  waitsForNextRise_ = false;
  listener_.sequenceStart(*pulse_, at);
  pulse_.reset();
}

void MipiLines::advance(uint64_t position) {
  if (rested_ || position < lastChange_ || position - lastChange_ < restSamples_) return;
  rested_ = true;
  pulse_.reset();
  clockRise_.reset();
  waitsForNextRise_ = false;
  listener_.rest(lastChange_ + restSamples_);
}

uint64_t MipiLines::oldestOpen() const {
  return (std::min)(pulse_.value_or(UINT64_MAX), clockRise_.value_or(UINT64_MAX));
}

std::expected<void, std::string> decodeMipiLines(std::string_view protocol, const plugin::DecodeJob& job,
                                                 plugin::DecodeInput& input, MipiListener& listener) {
  const auto sclk = job.channel("sclk");
  const auto sdata = job.channel("sdata");
  if (!sclk || !sdata) return std::unexpected(std::format("{} needs both SCLK and SDATA", protocol));
  MipiLines lines(listener, (std::max)(job.sampleRateMilliHz / kMilliHzPerRestSample, kShortestRest));
  auto oldestOpen = [&lines, &listener](uint64_t position) {
    lines.advance(position);
    return (std::min)(lines.oldestOpen(), listener.oldestOpen());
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
