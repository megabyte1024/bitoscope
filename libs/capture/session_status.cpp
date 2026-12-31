/*
 * SPDX-License-Identifier: MIT
 */

#include "session_status.h"

namespace bitoscope::capture {

CaptureStatus statusOf(const StatusFacts& facts) {
  if (facts.data_failed) return CaptureStatus::Failed;
  if (facts.stream_ended && !facts.end_noticed_before) {
    if (!facts.every_window_stored) return CaptureStatus::Running;
    if (!facts.memory_full_before_stream_end) return CaptureStatus::Failed;
  }
  if (facts.abandon_asked) return CaptureStatus::Interrupted;
  if (facts.stop_asked) return CaptureStatus::Stopped;
  if (facts.end_noticed_before) return *facts.end_noticed_before;
  if (facts.trigger_time_over) return CaptureStatus::Interrupted;
  if (facts.memory_full) return CaptureStatus::Full;
  if (facts.every_sample_arrived) {
    if (!facts.every_window_stored) return CaptureStatus::Running;
    return facts.session_stop_asked ? CaptureStatus::Stopped : CaptureStatus::Complete;
  }
  if (facts.silent_too_long) return CaptureStatus::TimedOut;
  if (facts.session_stop_asked) return CaptureStatus::Stopped;
  return CaptureStatus::Running;
}

}
