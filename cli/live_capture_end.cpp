/*
 * SPDX-License-Identifier: MIT
 */

#include "live_capture_end.h"

#include <format>

#include "numbers_as_text.h"

namespace bitoscope::cli {

using display_text::withThousands;

std::string describeCaptureEnd(const ipc::la::CaptureEnded& ended) {
  switch (ended.reason) {
    case ipc::la::EndReason::sampleLimitReached:
      return "sample limit reached";
    case ipc::la::EndReason::failure:
      return std::format("failed: {}", ended.message);
    case ipc::la::EndReason::unspecified:
      break;
  }
  return std::format("ended (reason {}): {}", static_cast<unsigned>(ended.reason), ended.message);
}

std::expected<void, std::string> resultOfLiveCapture(std::string_view driver_device_id,
                                                     const std::optional<ipc::la::CaptureEnded>& ended,
                                                     const RingSummaryTotals& totals, uint64_t sample_limit) {
  const auto failed = [driver_device_id](std::string_view how) {
    return std::unexpected(std::format("capture on '{}' {}", driver_device_id, how));
  };
  if (totals.end == RingSummaryEnd::ReaderFailed) return failed("failed: program could not read on");
  const bool reached_limit = ended && ended->reason == ipc::la::EndReason::sampleLimitReached;
  if (ended && !reached_limit) return failed(describeCaptureEnd(*ended));
  if (totals.end == RingSummaryEnd::Failed) return failed("failed: driver could not deliver all samples");
  if (totals.end == RingSummaryEnd::Invalid) return failed("failed: bulk ring broke its protocol");
  if (totals.samples == 0) return failed("gave no sample");
  if (reached_limit && totals.next_sample < sample_limit) {
    return failed(std::format("ended after {} of {} samples", withThousands(totals.next_sample),
                              withThousands(sample_limit)));
  }
  return {};
}

}
