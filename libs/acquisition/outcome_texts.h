/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "capture_plan.h"
#include "capture_session.h"
#include "capture_writer.h"
#include "trigger_request.h"

namespace bitoscope::acquisition {

struct TriggerTimeout {
  uint64_t seconds = 0;
  std::string_view setting;
};

std::string formatCaptureId(uint64_t id);

std::string describeUnanswered(std::string_view why);

std::string addedText(const std::optional<std::string>& text);

std::string describeEnd(capture::CaptureStatus end, uint64_t inactivity_timeout_ms,
                        std::optional<TriggerTimeout> trigger_timeout = std::nullopt,
                        const std::optional<std::string>& unanswered = std::nullopt,
                        const std::optional<std::string>& told_after_end = std::nullopt);

std::string describeCaptured(const capture::CaptureSummary& summary, const capture::CapturePlan& plan, std::string_view then);

std::string describeEarlyEnd(const capture::CaptureSummary& summary, const capture::CapturePlan& plan,
                             uint64_t inactivity_timeout_ms, std::optional<TriggerTimeout> trigger_timeout = std::nullopt,
                             const std::optional<std::string>& unanswered = std::nullopt,
                             const std::optional<std::string>& told_after_end = std::nullopt);

std::string describeTally(const capture::CaptureSession& capture, uint64_t capture_id);

std::string describeStored(const capture::CaptureProgress& progress);

std::expected<capture::Shortfall, std::string> describeShortfall(const capture::CaptureSummary& summary,
                                                                 const capture::CaptureSession& capture,
                                                                 const std::optional<trigger::TriggerRequest>& trigger);

}
