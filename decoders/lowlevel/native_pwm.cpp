/*
 * SPDX-License-Identifier: MIT
 */

#include "native_pwm.h"

#include <array>
#include <cstdlib>

#include "mul_div.h"
#include "pwm_classes.h"
#include "pwm_line.h"

namespace bitoscope::decoders_lowlevel {

namespace {

constexpr uint64_t kMicrosecondsMilliHz = 1'000'000'000;

std::string optionOr(const plugin::DecodeJob& job, const std::string& name, std::string_view otherwise) {
  const auto chosen = job.options.find(name);
  return chosen == job.options.end() ? std::string(otherwise) : chosen->second;
}

uint64_t number(const plugin::DecodeJob& job, const std::string& name) {
  return std::strtoull(optionOr(job, name, "0").c_str(), nullptr, 10);
}

PwmLimits limitsOf(const plugin::DecodeJob& job) {
  const uint64_t rate = job.sampleRateMilliHz;
  PwmLimits limits;
  if (const uint64_t us = number(job, "min_pulse_us"); us != 0) {
    limits.shortestPulse = fixed_math::mulDivCeil(us, rate, kMicrosecondsMilliHz).value_or(limits.longestPulse);
  }
  if (const uint64_t us = number(job, "max_pulse_us"); us != 0) {
    limits.longestPulse = fixed_math::mulDivFloor(us, rate, kMicrosecondsMilliHz);
  }
  limits.lowestDuty = number(job, "min_duty");
  if (const uint64_t percent = number(job, "max_duty"); percent != 0) limits.highestDuty = percent;
  return limits;
}

}

plugin::DecoderDeclaration NativePwm::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "pwm";
  d.display = "PWM";
  d.version = "0.6.0";
  d.channels = {{.name = "line", .description = "signal with pulse width modulation", .display = "Line"}};
  d.options = {{.name = "active",
                .description = "level of pulse",
                .defaultValue = "high",
                .allowedValues = {{"high", "High"}, {"low", "Low"}},
                .display = "Pulse level"}};
  const auto limit = [&d](std::string_view name, std::string_view description, int64_t most, std::string_view display) {
    d.options.push_back({.name = std::string(name),
                         .description = std::string(description),
                         .type = plugin::OptionType::integer,
                         .defaultValue = "0",
                         .min = 0,
                         .max = most,
                         .display = std::string(display)});
  };
  limit("min_pulse_us", "shortest allowed pulse in microseconds, 0: no limit", 10'000'000, "Shortest pulse, us");
  limit("max_pulse_us", "longest allowed pulse in microseconds, 0: no limit", 10'000'000, "Longest pulse, us");
  limit("min_duty", "lowest allowed duty cycle in percent, 0: no limit", 100, "Lowest duty cycle, %");
  limit("max_duty", "highest allowed duty cycle in percent, 0: no limit", 100, "Highest duty cycle, %");
  d.classes = pwm::classes();
  d.rows = {{pwm::kRowSignal, "Signal"}, {pwm::kRowEvents, "Events"}, {pwm::kRowErrors, "Errors"}};
  d.toldLateRows = {pwm::kRowSignal};
  return d;
}

std::expected<void, std::string> NativePwm::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  return {};
}

std::expected<void, std::string> NativePwm::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                   plugin::Annotations& out) {
  const auto line = job.channel("line");
  if (!line) return std::unexpected("PWM needs its line");
  PwmLine signal(job.sampleRateMilliHz, optionOr(job, "active", "high") == "low", limitsOf(job), out);
  auto progress = [&signal](uint64_t position) { return signal.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input, std::array<plugin::WatchedLine, 1>{{{*line, plugin::Edge::any}}}, std::array<uint32_t, 0>{},
      [&signal](uint32_t levels) {
        signal.start((levels & 1u) != 0);
        return true;
      },
      [&signal](const auto& c) {
        signal.edge(c.at(), c.after(0));
        return true;
      });
  if (end) signal.finish(*end);
  return {};
}

}
