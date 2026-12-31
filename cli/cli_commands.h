/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ostream>
#include <string>

#include "cli_args.h"
#include "driver_device.h"
#include "facet_client.h"
#include "host_ring.h"
#include "ipc_la_acquisition.h"
#include "ring_config.h"
#include "ring_summary.h"

namespace bitoscope::cli {

struct StartCaptureSeams {
  acquisition::CreateRingFn create_ring;
  std::function<uint64_t()> new_capture_id;
  std::optional<acquisition::RingGeometry> ring_geometry_for_test;
  std::chrono::milliseconds end_wait{2000};
  RingSummaryConfig summary;
  std::function<std::optional<std::string>()> driver_closed;
  std::function<std::optional<ipc::la::CaptureEnded>(uint64_t capture_id)> capture_ended;
};

std::expected<void, std::string> runAction(const CliOptions& opts, const host::pipe::DriverDevice& session,
                                           host::FacetTransport& transport, std::ostream& out,
                                           const std::function<void()>& hold, const StartCaptureSeams& capture_seams = {});

}
