/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <optional>

namespace bitoscope::capture {

enum class CaptureStatus { Running, Complete, Full, Interrupted, TimedOut, Failed, Stopped };

struct StatusFacts {
  bool data_failed = false;
  bool stream_ended = false;
  bool memory_full_before_stream_end = false;
  bool every_window_stored = false;
  bool abandon_asked = false;
  bool stop_asked = false;
  std::optional<CaptureStatus> end_noticed_before;
  bool trigger_time_over = false;
  bool memory_full = false;
  bool every_sample_arrived = false;
  bool silent_too_long = false;
  bool session_stop_asked = false;
};

CaptureStatus statusOf(const StatusFacts& facts);

}
