/*
 * SPDX-License-Identifier: MIT
 */

#include "run_intake.h"

#include <format>
#include <new>
#include <utility>

#include "ring_encoding.h"

namespace bitoscope::capture {

std::expected<RunIntake, std::string> RunIntake::create(const CapturePlan& plan) {
  auto assembler = RunWindowAssembler::create(plan.channels(), plan.samplesPerWindow());
  if (!assembler) return std::unexpected(assembler.error());
  try {
    return RunIntake(std::move(*assembler), StreamLag(plan.sampleRateMilliHz()),
                     std::vector<std::span<const uint8_t>>(plan.channels()));
  } catch (const std::bad_alloc&) {
    return std::unexpected(std::format("no memory for {} channel segments", plan.channels()));
  }
}

RunIntake::RunIntake(RunWindowAssembler assembler, StreamLag lag, std::vector<std::span<const uint8_t>> segments)
    : assembler_(std::move(assembler)), lag_(lag), segments_(std::move(segments)) {}

std::expected<void, std::string> RunIntake::add(const host::ChunkView& chunk, uint64_t now_ms, const Emit& emit) {
  constexpr uint64_t kTooFarBehindMs = 100;
  const uint64_t behind_ms = lag_.behindMs(now_ms, chunk.first_sample_index + chunk.num_samples);
  packing_ = behind_ms > kTooFarBehindMs ? RunPacking::AsTheyCame : RunPacking::AsPulses;
  if (auto split = plugin_ring::splitChannelRuns(chunk.payload, chunk.num_channels, segments_); !split) {
    return std::unexpected(split.error());
  }
  return assembler_.add(chunk.first_sample_index, chunk.num_samples, segments_, emit);
}

}
