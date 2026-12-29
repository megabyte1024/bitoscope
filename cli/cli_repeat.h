/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <ostream>
#include <span>
#include <string>

#include "capture_writer.h"
#include "cli_acquire.h"
#include "cli_args.h"
#include "cli_decode.h"
#include "cli_save.h"

namespace bitoscope::cli {

struct RepeatSeams {
  std::function<std::shared_ptr<bitoscope::capture::CaptureWriter>(const std::string& path)> make_writer;
  std::function<void(std::chrono::milliseconds most)> wait_unless_stopped;
  std::span<ConfiguredDecoder> decoders{};
  FinishSeams finish{};
  std::function<void(const acquisition::AcquireResult&)> on_result{};
};

std::expected<void, std::string> checkRepeatOutput(const CliOptions& opts);

int runRepeat(const CliOptions& opts, const bitoscope::host::pipe::DriverDevice& session,
              bitoscope::host::FacetTransport& transport, std::ostream& out, AcquireSeams& seams,
              RepeatSeams& repeat);

}
