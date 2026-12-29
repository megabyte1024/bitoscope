/*
 * SPDX-License-Identifier: MIT
 */

#include "live_run_capture.h"

#include <utility>

namespace bitoscope::gui_decode {

LiveRunCapture::LiveRunCapture(std::shared_ptr<const decoder_host::GrowingCapture> growing, std::uint64_t boundSamples)
    : growing_(std::move(growing)), boundSamples_(boundSamples) {}

std::shared_ptr<const bitoscope::decode::CaptureSamples> LiveRunCapture::samples() const {
  return std::make_shared<const decoder_host::GrowingSamples>(growing_, end_, boundSamples_);
}

void LiveRunCapture::keep(bitoscope::capture::CaptureExtent stored, SignalViewSource views) {
  {
    const std::lock_guard lock(mutex_);
    if (views_) return;
    views_ = std::move(views);
  }
  end_->keep(stored);
}

std::expected<std::shared_ptr<const bitoscope::decode::SignalView>, std::string> LiveRunCapture::finishedView(
  std::stop_token stop) const {
  for (;;) {
    SignalViewSource views;
    {
      const std::lock_guard lock(mutex_);
      views = views_;
    }
    if (views) return views();
    if (stop.stop_requested()) return std::unexpected(std::string("cancelled"));
    (void)end_->waitForStored(decoder_host::kGrowingFeedWait);
  }
}

}
