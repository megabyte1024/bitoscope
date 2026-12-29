/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <ostream>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "acquisition.h"
#include "capture_writer.h"
#include "cli_args.h"
#include "cli_decode.h"
#include "driver_device.h"

namespace bitoscope::cli {

enum class FinishProblem { Interrupted, NotSaved, NotDecoded };

struct FinishError {
  FinishProblem problem = FinishProblem::NotSaved;
  std::string text;
};

struct FinishSeams {
  std::function<bool()> interrupted{};
  std::function<std::string_view()> interrupted_by = [] { return std::string_view("interrupted (Ctrl+C)"); };
  std::stop_token stop{};
  std::function<uint64_t()> most_result_bytes{};
  std::function<void(uint64_t stored)> before_store_for_test{};
  std::ostream* err = &std::cerr;
};

std::optional<std::string> interruptedDuringStop(const FinishSeams& seams);

std::expected<void, FinishError> finishAcquisition(const CliOptions& opts, const acquisition::AcquireResult& result,
                                                   const bitoscope::host::pipe::DriverDevice& session,
                                                   bitoscope::capture::CaptureWriter* writer, std::ostream& out,
                                                   std::span<ConfiguredDecoder> decoders = {},
                                                   const FinishSeams& seams = {});

}
