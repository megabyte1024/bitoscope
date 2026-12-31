/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

#include "capture_plan.h"
#include "chunk_view.h"
#include "run_window.h"
#include "run_window_assembler.h"
#include "stream_lag.h"

namespace bitoscope::capture {

class RunIntake {
 public:
  using Emit = RunWindowAssembler::Emit;

  static std::expected<RunIntake, std::string> create(const CapturePlan& plan);

  std::expected<void, std::string> add(const host::ChunkView& chunk, uint64_t now_ms, const Emit& emit);
  std::expected<void, std::string> flush(const Emit& emit) { return assembler_.flush(emit); }

  uint64_t windowStart() const { return assembler_.windowStart(); }
  RunPacking packing() const { return packing_; }

 private:
  RunIntake(RunWindowAssembler assembler, StreamLag lag, std::vector<std::span<const uint8_t>> segments);

  RunWindowAssembler assembler_;
  StreamLag lag_;
  std::vector<std::span<const uint8_t>> segments_;
  RunPacking packing_ = RunPacking::AsPulses;
};

}
