/*
 * SPDX-License-Identifier: MIT
 */

#include "capture_check.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <expected>
#include <format>
#include <memory>
#include <stop_token>
#include <thread>
#include <utility>
#include <variant>

#include "acquisition.h"
#include "capture_allocator.h"
#include "capture_plan.h"
#include "device_properties.h"
#include "connection_link.h"
#include "facet_access.h"
#include "path_text.h"
#include "pipe_driver_host.h"
#include "read_samples.h"
#include "system_memory_probe.h"
#include "test_pattern_check.h"

namespace bitoscope::driver_conformance {

namespace {

namespace pd = bitoscope::capture::plan_detail;

constexpr std::array kCaptureRules = {
    Rule{"sample-limit", true,
         "captures of 1, 63, 64, 65 and 1'000'003 samples on every channel end with exactly that many, whole"},
    Rule{"channel-masks", true,
         "captures on first N channels for every N, on top channel alone, on every other channel and on each rate group "
         "at its highest rate work, whole"},
    Rule{"stop", true, "STOP during capture is answered within host's wait and capture keeps what arrived, whole"},
    Rule{"content", false, "with test pattern on, every captured channel carries its counter bit for bit, in order"},
};

constexpr std::array<uint64_t, 5> kLimits = {1, 63, 64, 65, 1'000'003};
constexpr uint64_t kMaskSamples = 65'537;
constexpr uint64_t kStopSamples = uint64_t{1} << 26;
constexpr uint64_t kLowestCheckedRateMilliHz = 1'000'000'000;

std::vector<uint32_t> channelsOf(uint32_t mask) {
  std::vector<uint32_t> channels;
  for (uint32_t c = 0; c < 32; ++c) {
    if (((mask >> c) & 1u) != 0) channels.push_back(c);
  }
  return channels;
}

uint32_t firstChannels(uint32_t count) { return count >= 32 ? 0xFFFF'FFFFu : (uint32_t{1} << count) - 1; }

std::vector<uint32_t> maskShapes(uint32_t numChannels) {
  std::vector<uint32_t> masks;
  const auto add = [&](uint32_t mask) {
    if (std::ranges::find(masks, mask) == masks.end()) masks.push_back(mask);
  };
  for (uint32_t n = 1; n <= numChannels; ++n) add(firstChannels(n));
  add(uint32_t{1} << (numChannels - 1));
  add(firstChannels(numChannels) & 0x5555'5555u);
  return masks;
}

std::optional<uint64_t> rateForEveryShape(const host::pipe::LaCapabilities& caps) {
  if (caps.num_channels == 0 || caps.num_channels > 32) return std::nullopt;
  const std::vector<uint32_t> shapes = maskShapes(caps.num_channels);
  const auto allowed = [&](uint64_t rate) {
    return std::ranges::all_of(shapes, [&](uint32_t mask) { return caps.allowsRate(mask, rate); });
  };
  std::optional<uint64_t> lowestFast;
  std::optional<uint64_t> highest;
  for (const uint64_t rate : caps.supported_sample_rates_milli_hz) {
    if (!allowed(rate)) continue;
    if (rate >= kLowestCheckedRateMilliHz && (!lowestFast || rate < *lowestFast)) lowestFast = rate;
    if (!highest || rate > *highest) highest = rate;
  }
  return lowestFast ? lowestFast : highest;
}

uint64_t highestRateOn(const host::pipe::LaCapabilities& caps, uint32_t mask, uint64_t atLeast) {
  uint64_t highest = atLeast;
  for (const uint64_t rate : caps.supported_sample_rates_milli_hz) {
    if (rate > highest && caps.allowsRate(mask, rate)) highest = rate;
  }
  return highest;
}

bool listsTestPattern(const host::pipe::DriverDevice& device) {
  for (const ipc::FacetInfo& facet : device.device.facets) {
    if (facet.name != ipc::la::kFacetName) continue;
    const ipc::props::Property* property = device_properties::findProperty(facet.properties, kTestPatternProperty);
    return property != nullptr && std::holds_alternative<ipc::props::BooleanSpec>(property->type);
  }
  return false;
}

struct Rules {
  RuleResult limit{"sample-limit", true, Verdict::pass, {}, {}};
  RuleResult masks{"channel-masks", true, Verdict::pass, {}, {}};
  RuleResult stop{"stop", true, Verdict::pass, {}, {}};
  RuleResult content{"content", false, Verdict::pass, {}, {}};

  std::vector<RuleResult> all() const { return {limit, masks, stop, content}; }

  void skipAll(const std::string& reason) {
    for (RuleResult* rule : {&limit, &masks, &stop, &content}) {
      rule->verdict = Verdict::skip;
      rule->skipReason = reason;
    }
  }

  void doNotApply(const std::string& reason) {
    skipAll(reason);
    for (RuleResult* rule : {&limit, &masks, &stop, &content}) rule->required = false;
  }

  void failAll(const std::string& problem) {
    for (RuleResult* rule : {&limit, &masks, &stop, &content}) fail(*rule, problem);
  }

  static void fail(RuleResult& rule, std::string problem) {
    rule.verdict = Verdict::fail;
    rule.problems.push_back(std::move(problem));
  }
};

class StopListener final : public acquisition::AcquisitionEvents {
 public:
  void warning([[maybe_unused]] uint32_t device, const acquisition::AcquireWarning& warning) override {
    if (warning.kind == acquisition::AcquireWarning::Kind::NotStopped) notStopped = warning.text;
  }

  std::optional<std::string> notStopped;
};

struct Wanted {
  uint32_t mask = 0;
  uint64_t samples = 0;
  uint64_t rateMilliHz = 0;
};

std::string describe(const Wanted& wanted) {
  return std::format("capture of {}{}{} at {}", pd::withThousands(wanted.samples),
                     wanted.samples == 1 ? " sample on " : " samples on ", display_text::channelsText(wanted.mask),
                     display_text::formatFrequency(wanted.rateMilliHz));
}

class Captures {
 public:
  Captures(host::DeviceLink& link, host::pipe::DriverDevice device, bool testPattern, const CaptureCheckOptions& options)
      : link_(link), device_(std::move(device)), testPattern_(testPattern), options_(options) {}

  std::expected<acquisition::AcquireResult, std::string> run(const Wanted& wanted, bool stopAtFirstChunk) {
    acquisition::AcquireRequest request;
    request.channel_mask = wanted.mask;
    request.sample_rate_milli_hz = wanted.rateMilliHz;
    request.total_samples = wanted.samples;
    if (testPattern_) request.properties.push_back(ipc::props::PropertyValue{std::string(kTestPatternProperty), true});

    bitoscope::capture::SystemMemoryProbe probe;
    bitoscope::capture::SystemBlockSource blocks;
    acquisition::AcquisitionSeams seams{probe, blocks};
    seams.now_ms = [] {
      return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count());
    };
    if (options_.inactivityTimeoutMsForTest) seams.inactivity_timeout_ms = *options_.inactivityTimeoutMsForTest;
    seams.abandon = options_.end;
    std::shared_ptr<bitoscope::capture::CaptureSession> session;
    seams.on_session = [&session](std::shared_ptr<bitoscope::capture::CaptureSession> attached) {
      if (attached) session = std::move(attached);
    };
    std::stop_source firstChunkSeen;
    seams.stop = firstChunkSeen.get_token();
    seams.sleep_ms = [&session, &firstChunkSeen, stopAtFirstChunk](uint64_t ms) {
      std::this_thread::sleep_for(std::chrono::milliseconds(ms));
      if (stopAtFirstChunk && session && session->chunksReceived() > 0) firstChunkSeen.request_stop();
    };

    StopListener events;
    const acquisition::SessionDevice device{device_, link_, std::move(request), [this] { return link_.closedReason(); },
                                            [this] { return link_.deviceLostReason(); }, {}};
    acquisition::SessionRequest once;
    once.start_retries = 0;
    auto result = acquisition::acquire(device, once, seams, events);
    if (events.notStopped) return std::unexpected(std::move(*events.notStopped));
    return result;
  }

  std::optional<std::string> contentDifference(uint32_t mask, const acquisition::AcquireResult& result) const {
    const uint64_t count = result.summary.stored_samples;
    std::vector<uint8_t> bits(static_cast<size_t>((count + 7) / 8));
    const std::vector<uint32_t> channels = channelsOf(mask);
    for (uint32_t lane = 0; lane < channels.size(); ++lane) {
      if (auto read = bitoscope::capture::readSamples(result.session->buffer(), lane, 0, count, bits); !read) {
        return std::format("stored capture could not be read: {}", read.error());
      }
      if (auto difference = testPatternDifference(channels[lane], bits, count)) return difference;
    }
    return std::nullopt;
  }

 private:
  host::DeviceLink& link_;
  host::pipe::DriverDevice device_;
  bool testPattern_;
  const CaptureCheckOptions& options_;
};

void checkContent(Rules& rules, const Captures& captures, const Wanted& wanted, const acquisition::AcquireResult& result,
                  uint64_t& compared) {
  ++compared;
  if (auto difference = captures.contentDifference(wanted.mask, result)) {
    Rules::fail(rules.content, std::format("{}: {}", describe(wanted), *difference));
  }
}

}

std::span<const Rule> captureRules() { return kCaptureRules; }

CaptureCheck runCaptureRules(const CaptureCheckOptions& options) {
  Rules rules;
  CaptureCheck check;
  host::PipeDriverHostOptions hostOptions;
  hostOptions.driverDirectory = options.driver.parent_path();
  hostOptions.onStderrLine = options.onDriverStderr ? options.onDriverStderr : [](std::string_view) {};
  host::PipeDriverHost host(std::move(hostOptions));
  const std::string driver = display_text::pathText(options.driver.stem());

  auto list = host.listDevices(driver, {}, options.end);
  if (!list) {
    rules.skipAll(std::format("no device list to capture from: {}", list.error()));
    check.results = rules.all();
    return check;
  }
  const auto available = [](const ipc::DeviceInfo& device) {
    return device.unavailable == ipc::UnavailableReason::none;
  };
  const auto usable = std::ranges::find_if(list->devices, [&available](const ipc::DeviceInfo& device) {
    return available(device) &&
           std::ranges::any_of(device.facets, [](const ipc::FacetInfo& f) { return f.name == ipc::la::kFacetName; });
  });
  if (usable == list->devices.end()) {
    if (std::ranges::any_of(list->devices, available)) {
      rules.doNotApply("no available device has logic analyzer");
    } else {
      rules.skipAll("no available device to capture from");
    }
    check.results = rules.all();
    return check;
  }

  auto connection = host.connect(driver, usable->id, {}, options.end);
  const std::optional<ipc::DeviceInfo> handshake = connection ? (*connection)->device() : std::nullopt;
  if (!handshake) {
    rules.failAll(std::format("device {} could not be opened{}", usable->id,
                              connection ? "" : std::format(": {}", connection.error().message)));
    check.results = rules.all();
    return check;
  }
  const host::pipe::DriverDevice device{std::format("{}/{}", driver, usable->id), *handshake};
  host::ConnectionLink link(std::move(*connection), host::OpenedDevice{*handshake, {}}, host.requestTimeout());
  const std::stop_callback endsWaits(options.end, [&link] { link.endWaits(); });
  auto la = acquisition::makeLaClient(device, link);
  if (!la) {
    rules.failAll(std::format("device {}: {}", usable->id, la.error()));
    check.results = rules.all();
    return check;
  }
  const host::pipe::LaCapabilities caps = la->capabilities();
  const std::optional<uint64_t> rate = rateForEveryShape(caps);
  if (!rate) {
    rules.failAll(std::format("device {} lists no sample rate that every choice of channels allows", usable->id));
    check.results = rules.all();
    return check;
  }
  const bool testPattern = listsTestPattern(device);
  check.target = std::format("capturing from device {} at {}", usable->id, display_text::formatFrequency(*rate));
  Captures captures(link, device, testPattern, options);
  uint64_t compared = 0;
  const uint32_t allChannels = firstChannels(caps.num_channels);

  const auto captureWhole = [&](RuleResult& rule, const Wanted& wanted) {
    if (options.end.stop_requested()) return;
    auto result = captures.run(wanted, false);
    if (!result) return Rules::fail(rule, std::format("{}: {}", describe(wanted), result.error()));
    if (testPattern) checkContent(rules, captures, wanted, *result, compared);
  };
  for (const uint64_t samples : kLimits) captureWhole(rules.limit, {allChannels, samples, *rate});
  for (const uint32_t mask : maskShapes(caps.num_channels)) captureWhole(rules.masks, {mask, kMaskSamples, *rate});
  for (const ipc::la::RateGroup& group : caps.rate_groups) {
    captureWhole(rules.masks, {group.channelMask, kMaskSamples, highestRateOn(caps, group.channelMask, *rate)});
  }

  const Wanted untilStopped{allChannels, options.stopSamplesForTest.value_or(kStopSamples), *rate};
  auto stopped = captures.run(untilStopped, true);
  if (!stopped) {
    Rules::fail(rules.stop, std::format("{}: {}", describe(untilStopped), stopped.error()));
  } else if (stopped->summary.stored_samples >= untilStopped.samples) {
    Rules::fail(rules.stop, std::format("{}: capture ended by itself before STOP was sent; STOP not checked",
                                        describe(untilStopped)));
  } else if (testPattern) {
    checkContent(rules, captures, untilStopped, *stopped, compared);
  }

  if (!testPattern) {
    rules.content.verdict = Verdict::skip;
    rules.content.skipReason = std::format("content not checked: driver offers no test pattern (boolean property {})",
                                           kTestPatternProperty);
  } else if (compared == 0) {
    rules.content.verdict = Verdict::skip;
    rules.content.skipReason = "content not checked: no capture completed";
  }
  check.results = rules.all();
  return check;
}

}
