/*
 * SPDX-License-Identifier: MIT
 */

#include "native_usb.h"

#include <array>
#include <format>

#include "numbers_as_text.h"
#include "usb_bus.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kLeastFullRate = 48'000'000'000;
constexpr uint64_t kLeastLowRate = 6'000'000'000;
constexpr uint64_t kLateness = 1'000'000;

UsbState stateOf(bool dp, bool dm) { return static_cast<UsbState>((dp ? 1 : 0) | (dm ? 2 : 0)); }

UsbBusSetup setupOf(const plugin::DecodeJob& job) {
  UsbBusSetup setup{.rateMilliHz = job.sampleRateMilliHz, .showBits = job.option("show_bits") != "no"};
  const std::string_view speed = job.option("speed");
  if (speed == "low") setup.lowBus = true;
  if (speed == "full") setup.lowBus = false;
  return setup;
}

}

std::expected<void, std::string> NativeUsb::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  const bool full = job.option("speed") == "full";
  const uint64_t least = full ? kLeastFullRate : kLeastLowRate;
  if (job.sampleRateMilliHz < least) {
    return std::unexpected(std::format("sample rate {} is too low for {} speed: at least {} is needed",
                                       display_text::formatFrequency(job.sampleRateMilliHz), full ? "full" : "low",
                                       display_text::formatFrequency(least)));
  }
  return {};
}

uint64_t NativeUsb::lateSamples(const plugin::DecodeJob& job) const { return job.sampleRateMilliHz / kLateness + 1; }

std::expected<void, std::string> NativeUsb::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto dp = job.channel("dp");
  const auto dm = job.channel("dm");
  if (!dp || !dm) return std::unexpected("USB needs D+ and D-");
  const auto packets = out.output(job, "packets");
  if (!packets) return std::unexpected(packets.error());

  UsbBus bus(setupOf(job), out, *packets);
  auto progress = [&bus](uint64_t position) { return bus.oldestOpenAt(position); };
  input.onProgress(progress);

  const std::array<plugin::WatchedLine, 2> watched{{{*dp, plugin::Edge::any}, {*dm, plugin::Edge::any}}};
  const auto end = plugin::forEachChange(
      input, watched, std::array<uint32_t, 0>{},
      [&bus](uint32_t levels) {
        bus.start(stateOf((levels & 1u) != 0, (levels & 2u) != 0));
        return true;
      },
      [&bus](const auto& c) {
        bus.change(c.at(), stateOf(c.after(0), c.after(1)));
        return true;
      });
  if (end) bus.finish(*end);
  return {};
}

}
