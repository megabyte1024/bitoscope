/*
 * SPDX-License-Identifier: MIT
 */

#include "outcome_texts.h"

#include <format>

#include "numbers_as_text.h"

namespace bitoscope::acquisition {

using capture::CaptureStatus;
using display_text::withThousands;

namespace {

std::string secondsOf(const TriggerTimeout& timeout) {
  return timeout.setting.empty() ? std::format("{} s", timeout.seconds)
                                 : std::format("{} s ({})", timeout.seconds, timeout.setting);
}

}

std::string formatCaptureId(uint64_t id) { return std::format("{:#018x}", id); }

std::string describeUnanswered(std::string_view why) {
  return std::format("it is not known whether trigger had fired: {}", why);
}

std::string addedText(const std::optional<std::string>& text) { return text ? std::format("; {}", *text) : std::string(); }

std::string describeEnd(CaptureStatus end, uint64_t inactivity_timeout_ms, std::optional<TriggerTimeout> trigger_timeout,
                        const std::optional<std::string>& unanswered, const std::optional<std::string>& told_after_end) {
  switch (end) {
    case CaptureStatus::TimedOut:
      return std::format("no data for {} ms", inactivity_timeout_ms);
    case CaptureStatus::Interrupted:
      if (trigger_timeout.has_value() && unanswered.has_value()) {
        return std::format("time for trigger was over after {}, and {}", secondsOf(*trigger_timeout),
                           describeUnanswered(*unanswered));
      }
      if (trigger_timeout.has_value()) {
        return std::format("trigger did not fire within {}{}", secondsOf(*trigger_timeout), addedText(told_after_end));
      }
      return "interrupted";
    case CaptureStatus::Full:
      return "memory reserved for capture is full";
    case CaptureStatus::Stopped:
      return "stopped by user";
    case CaptureStatus::Complete:
    case CaptureStatus::Failed:
    case CaptureStatus::Running:
      break;
  }
  return "capture ended early";
}

std::string describeCaptured(const capture::CaptureSummary& summary, const capture::CapturePlan& plan, std::string_view then) {
  using capture::plan_detail::formatDuration;
  return std::format("captured {} of {} samples ({} of {}), then {}; nothing was saved", withThousands(summary.stored_samples),
                     withThousands(summary.requested_samples),
                     formatDuration(summary.stored_samples, plan.sampleRateMilliHz()),
                     formatDuration(summary.requested_samples, plan.sampleRateMilliHz()), then);
}

std::string describeEarlyEnd(const capture::CaptureSummary& summary, const capture::CapturePlan& plan,
                             uint64_t inactivity_timeout_ms, std::optional<TriggerTimeout> trigger_timeout,
                             const std::optional<std::string>& unanswered, const std::optional<std::string>& told_after_end) {
  return describeCaptured(summary, plan,
                          describeEnd(summary.end, inactivity_timeout_ms, trigger_timeout, unanswered, told_after_end));
}

std::string describeTally(const capture::CaptureSession& capture, uint64_t capture_id) {
  return std::format(" (capture id {}; {} chunk(s) of this capture arrived, {} of another capture ignored)",
                     formatCaptureId(capture_id), capture.chunksReceived(), capture.foreignChunks());
}

std::string describeStored(const capture::CaptureProgress& progress) {
  return std::format("{} of {} samples stored", progress.stored_samples, progress.requested_samples);
}

std::expected<capture::Shortfall, std::string> describeShortfall(const capture::CaptureSummary& summary,
                                                                 const capture::CaptureSession& capture,
                                                                 const std::optional<trigger::TriggerRequest>& trigger) {
  capture::Shortfall shortfall;
  shortfall.reason =
      summary.end == CaptureStatus::Stopped ? capture::ShortReason::StoppedByUser : capture::ShortReason::Memory;
  shortfall.requested_samples = summary.requested_samples;
  shortfall.stored_samples = summary.stored_samples;
  if (trigger.has_value()) {
    const uint64_t pre = trigger->pre_trigger_samples;
    const uint64_t count = capture.captureExtent().count;
    if (count < pre) {
      return std::unexpected(std::format(
          "kept capture does not hold its whole pre-trigger range: it holds {} samples, "
          "less than {} samples asked for before trigger",
          count, pre));
    }
    shortfall.requested_post_trigger_samples = trigger->post_trigger_samples;
    shortfall.stored_post_trigger_samples = count - pre;
  }
  return shortfall;
}

}
