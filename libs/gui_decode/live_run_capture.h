/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>

#include "capture_extent.h"
#include "decoder.h"
#include "growing_capture.h"
#include "signal_view_source.h"

namespace bitoscope::gui_decode {

class LiveRunCapture {
 public:
  LiveRunCapture(std::shared_ptr<const decoder_host::GrowingCapture> growing, std::uint64_t boundSamples);

  const std::shared_ptr<const decoder_host::GrowingCapture>& growing() const { return growing_; }
  std::shared_ptr<const decoder_host::CaptureEnd> end() const { return end_; }
  std::uint64_t boundSamples() const { return boundSamples_; }
  std::shared_ptr<const bitoscope::decode::CaptureSamples> samples() const;

  void keep(bitoscope::capture::CaptureExtent stored, SignalViewSource views);
  std::expected<std::shared_ptr<const bitoscope::decode::SignalView>, std::string> finishedView(
    std::stop_token stop) const;

 private:
  const std::shared_ptr<const decoder_host::GrowingCapture> growing_;
  const std::uint64_t boundSamples_;
  const std::shared_ptr<decoder_host::CaptureEnd> end_ = std::make_shared<decoder_host::CaptureEnd>();
  mutable std::mutex mutex_;
  SignalViewSource views_;
};

}
