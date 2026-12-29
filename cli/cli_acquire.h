/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ostream>
#include <string>

#include "acquisition.h"
#include "cli_args.h"
#include "cli_commands.h"
#include "cli_exit_codes.h"
#include "cli_output_check.h"
#include "facet_client.h"
#include "driver_device.h"
#include "raw_capture_buffer.h"
#include "ring_pump.h"
#include "status_line.h"

namespace bitoscope::cli {

struct AcquireSeams : acquisition::AcquisitionSeams {
  std::ostream* err = nullptr;
  TerminalLine* terminal = nullptr;
  std::function<std::optional<uint32_t>()> stderr_columns{};
  std::function<std::optional<std::string>()> driver_closed{};
  std::function<std::optional<std::string>()> device_lost{};
  std::function<std::optional<ipc::la::CaptureEnded>(uint64_t capture_id)> capture_ended{};
};

inline int exitCodeFor(const acquisition::AcquireResult& result) {
  return result.shortfall.has_value() ? kExitMemoryFull : kExitComplete;
}

namespace acquire_detail {

std::string describeTriggeredPlan(uint32_t channels, uint64_t sample_rate_milli_hz, uint64_t pre, uint64_t post);

void report(std::ostream& out, const bitoscope::capture::CaptureSummary& summary,
            const bitoscope::capture::CapturePlan& plan, const bitoscope::capture::CaptureSession& session);

void reportShort(std::ostream& out, const bitoscope::capture::CaptureSummary& summary,
                 const bitoscope::capture::CapturePlan& plan, const bitoscope::capture::CaptureSession& session);

}

std::expected<void, std::string> checkTriggerDecoders(const CliOptions& opts, const AcquireSeams& seams);

std::expected<void, std::string> checkStart(const CliOptions& opts,
                                            const bitoscope::host::pipe::DriverDevice& session,
                                            bitoscope::host::FacetTransport& transport, const AcquireSeams& seams);

std::expected<acquisition::AcquireResult, std::string> runAcquire(const CliOptions& opts,
                                                                  const bitoscope::host::pipe::DriverDevice& session,
                                                                  bitoscope::host::FacetTransport& transport,
                                                                  std::ostream& out, AcquireSeams& seams);

std::expected<acquisition::AcquireResult, std::string> checkCaptureAfterUpdate(
    CliOptions request, const bitoscope::host::pipe::DriverDevice& session, bitoscope::host::FacetTransport& transport,
    std::ostream& out, AcquireSeams& seams);

}
