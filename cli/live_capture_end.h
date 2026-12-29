/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "ipc_la_acquisition.h"
#include "ring_summary.h"

namespace bitoscope::cli {

std::string describeCaptureEnd(const ipc::la::CaptureEnded& ended);

std::expected<void, std::string> resultOfLiveCapture(std::string_view driver_device_id,
                                                     const std::optional<ipc::la::CaptureEnded>& ended,
                                                     const RingSummaryTotals& totals, uint64_t sample_limit);

}
