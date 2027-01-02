/*
 * SPDX-License-Identifier: MIT
 */

#include "native_quadrature.h"

#include <array>

#include "quadrature_classes.h"
#include "quadrature_counter.h"

namespace bitoscope::decoders_lowlevel {

plugin::DecoderDeclaration NativeQuadrature::declaration() const {
  plugin::DecoderDeclaration d;
  d.name = "quadrature";
  d.display = "Quadrature encoder";
  d.version = "0.6.0";
  d.channels = {{.name = "a", .description = "first line of encoder", .display = "A"},
                {.name = "b", .description = "second line of encoder", .display = "B"},
                {.name = "index", .description = "pulse once in turn", .optional = true, .display = "Index"}};
  d.options = {{.name = "steps_per_turn",
                .description = "steps in one turn, four for each line of disk, 0: not known",
                .type = plugin::OptionType::integer,
                .defaultValue = "0",
                .min = 0,
                .max = 1'000'000,
                .display = "Steps per turn"}};
  d.classes = quadrature::classes();
  d.rows = {{quadrature::kRowSteps, "Steps"}, {quadrature::kRowEvents, "Events"}, {quadrature::kRowErrors, "Errors"}};
  d.toldLateRows = {quadrature::kRowSteps};
  return d;
}

std::expected<void, std::string> NativeQuadrature::check(const plugin::DecodeJob& job) const {
  if (job.sampleRateMilliHz == 0) return std::unexpected("capture has no sample rate");
  return {};
}

std::expected<void, std::string> NativeQuadrature::decode(const plugin::DecodeJob& job, plugin::DecodeInput& input,
                                                          plugin::Annotations& out) {
  const auto a = job.channel("a");
  const auto b = job.channel("b");
  if (!a || !b) return std::unexpected("quadrature encoder needs its two lines");
  const auto index = job.channel("index");
  const bool hasIndex = index.has_value();
  QuadratureCounter counter(job.sampleRateMilliHz, static_cast<uint64_t>(job.optionInt("steps_per_turn").value_or(0)),
                            out);
  auto progress = [&counter](uint64_t position) { return counter.oldestOpenAt(position); };
  input.onProgress(progress);
  const auto end = plugin::forEachChange(
      input,
      std::array<plugin::WatchedLine, 3>{
          {{*a, plugin::Edge::any}, {*b, plugin::Edge::any}, {index.value_or(*a), plugin::Edge::any}}},
      std::array<uint32_t, 0>{},
      [&counter, hasIndex](uint32_t levels) {
        counter.start((levels & 1u) != 0, (levels & 2u) != 0, hasIndex && (levels & 4u) != 0);
        return true;
      },
      [&counter, hasIndex](const auto& c) {
        counter.change(c.at(), c.after(0), c.after(1), hasIndex && c.after(2));
        return true;
      });
  if (end) counter.finish(*end);
  return {};
}

}
